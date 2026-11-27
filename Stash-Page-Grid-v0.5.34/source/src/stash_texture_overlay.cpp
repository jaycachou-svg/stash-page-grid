#include "stash_texture_overlay.hpp"
#include <cstdio>
#include <functional>
#include "stash_overlay_host_api.hpp"
#include "stash_early_draw.hpp"
#include "stash_renderer_policy.hpp"
#include "standalone/d3d12_imgui_host.hpp"
#include "imgui.h"
#include "search_selection_styles.hpp"
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <array>
#include <cmath>
#include <memory>
#include <mutex>
#include <cstring>
#include <cstdio>
static_assert(IMGUI_VERSION_NUM==19150,"Overlay host requires exact ImGui 1.91.5 ABI");
namespace StashTexture { namespace {
using namespace StashSearch;using namespace RuffnecKk::OverlayHost;
// The 2x atlas has twelve tiles per skin, arranged 6 by 2 (RCDATA 2003).
// A 110x88 source tile gives 2x sampling when displayed at 55x44.
constexpr int TILE_W=110,TILE_H=88,TILE_COLS=6,TILE_ROWS=2;
constexpr int PAD=2;                       // Extend tile edges to prevent bilinear filtering from sampling adjacent tiles.
constexpr int SLOT_W=TILE_W+PAD*2,SLOT_H=TILE_H+PAD*2;
constexpr int ATLAS_W=SLOT_W*TILE_COLS,ATLAS_H=SLOT_H*TILE_ROWS*2;
// The classic iron texture is RCDATA 2001 and is sampled at 192x144.
// Its source inset is 9 px and the border width is min(4, min(w,h)/4).
// These values match the original material renderer.
constexpr int MAT_W=192,MAT_H=144,MAT_INSET=9;
// Darkred search background: 390x38 beam strip at 2x (RCDATA 2013).
// The upper lip, dark face and lower lip are baked into the strip.
// Draw one horizontally stretched quad with baked end fades.
constexpr int BEAM_W=390,BEAM_H=38;
constexpr int ULTRA_COLS=4,ULTRA_IDLE_TILES=7;
constexpr int ULTRA_W=SLOT_W*ULTRA_COLS,ULTRA_H=SLOT_H*2;
constexpr int MarkUltra=0x105A1A;
constexpr int MarkBeam=0x105A19;
constexpr int MarkMat=0x105A18;
constexpr int Mark=0x105A17;
constexpr char Owner[]="stash-page-grid-texture";
std::atomic<bool> ready{},stopping{true},retry{};
const D2RL::PluginContext* logContext{};
const HostApiV2* host{};
std::mutex lifecycleMutex;
std::mutex searchFontMutex;
constexpr float SearchLabelHeight = .70f;
std::mutex packetMutex;std::shared_ptr<const Frame> packet;std::atomic_bool frameVisible{};
struct NativeTooltips { std::array<IntRect, 12> rects{}; size_t count{}; };
NativeTooltips pendingTooltips; // consumed once per Present, with the overlay packet
// Slot 0 = classic material (RCDATA 2001), slot 1 = dark red skin (RCDATA 2002).
std::vector<unsigned char> rgba;
ImFont* labelFont{};ImFont* largeFont{};ImFont* numFont{};ImFont* numFontM{};ImFont* numFontL{};
ImFont* noteFont{};ImFont* noteFontM{};ImFont* noteFontL{};
int rectIndex{-1};bool atlasPacked{};
int atlasX{},atlasY{};
int atlasW{},atlasH{};
// Classic iron material occupies a separate 192x144 atlas rectangle.
std::vector<unsigned char> matRgba;int matRectIndex{-1};bool matPacked{};int matX{},matY{};
// Darkred search-box beam strip (RCDATA 2013).
std::vector<unsigned char> beamRgba;int beamRectIndex{-1};bool beamPacked{};int beamX{},beamY{};
std::vector<unsigned char> ultraRgba;
int ultraRectIndex{-1},ultraX{},ultraY{};
bool ultraPacked{};
int tokens[2]{};int tokenIndex{};uint64_t lastPoll{};bool bound{},loggedMaterial{},loggedFrame{},loggedMissing{};
void Info(const char* text){if(logContext)logContext->LogInfo(text);}
std::string Utf8(std::wstring_view text){if(text.empty())return {};int n=WideCharToMultiByte(CP_UTF8,0,text.data(),static_cast<int>(text.size()),nullptr,0,nullptr,nullptr);std::string r(n,0);WideCharToMultiByte(CP_UTF8,0,text.data(),static_cast<int>(text.size()),r.data(),n,nullptr,nullptr);return r;}
bool Decode(int resourceId,int width,int height,std::vector<unsigned char>* target=nullptr){
 auto& buffer=target?*target:rgba;
 if(buffer.size()==size_t(width)*height*4)return true;HMODULE self{};
 if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(&Decode),&self))return false;
 auto resource=FindResourceW(self,MAKEINTRESOURCEW(resourceId),RT_RCDATA);if(!resource)return false;
 const auto size=SizeofResource(self,resource);auto data=LockResource(LoadResource(self,resource));if(!data||!size)return false;
 auto com=CoInitializeEx(nullptr,COINIT_MULTITHREADED);bool ok=false;
 {using Microsoft::WRL::ComPtr;ComPtr<IWICImagingFactory> factory;ComPtr<IWICStream> stream;ComPtr<IWICBitmapDecoder> decoder;ComPtr<IWICBitmapFrameDecode> frame;ComPtr<IWICBitmapScaler> scaler;ComPtr<IWICFormatConverter> convert;
  if(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)))&&SUCCEEDED(factory->CreateStream(&stream))&&SUCCEEDED(stream->InitializeFromMemory(static_cast<BYTE*>(data),size))&&SUCCEEDED(factory->CreateDecoderFromStream(stream.Get(),nullptr,WICDecodeMetadataCacheOnLoad,&decoder))&&SUCCEEDED(decoder->GetFrame(0,&frame))&&SUCCEEDED(factory->CreateBitmapScaler(&scaler))&&SUCCEEDED(scaler->Initialize(frame.Get(),static_cast<UINT>(width),static_cast<UINT>(height),WICBitmapInterpolationModeFant))&&SUCCEEDED(factory->CreateFormatConverter(&convert))&&SUCCEEDED(convert->Initialize(scaler.Get(),GUID_WICPixelFormat32bppRGBA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom))){buffer.resize(size_t(width)*height*4);ok=SUCCEEDED(convert->CopyPixels(nullptr,static_cast<UINT>(width)*4,static_cast<UINT>(buffer.size()),buffer.data()));if(!ok)buffer.clear();}
 }if(SUCCEEDED(com))CoUninitialize();return ok;
}
// Atlas owns this buffer, including glyph ranges. No pointer into this DLL's
// static glyph tables survives plugin unload or a later host atlas rebuild.
ImFont* LoadFont(ImFontAtlas* atlas,const std::wstring& path,float px,ImFontConfig* config,const ImWchar* ranges){
 HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);if(file==INVALID_HANDLE_VALUE)return nullptr;LARGE_INTEGER size{};
 if(!GetFileSizeEx(file,&size)||size.QuadPart<=0||size.QuadPart>64*1024*1024){CloseHandle(file);return nullptr;}
 size_t count=0;while(ranges[count])++count;++count;const size_t offset=(static_cast<size_t>(size.QuadPart)+sizeof(ImWchar)-1)&~(sizeof(ImWchar)-1);
 auto* memory=static_cast<unsigned char*>(ImGui::MemAlloc(offset+count*sizeof(ImWchar)));if(!memory){CloseHandle(file);return nullptr;}DWORD read{};
 bool ok=ReadFile(file,memory,static_cast<DWORD>(size.QuadPart),&read,nullptr)&&read==size.QuadPart;CloseHandle(file);if(!ok){ImGui::MemFree(memory);return nullptr;}
 auto* owned=reinterpret_cast<ImWchar*>(memory+offset);std::memcpy(owned,ranges,count*sizeof(ImWchar));config->FontDataOwnedByAtlas=true;
 return atlas->AddFontFromMemoryTTF(memory,static_cast<int>(size.QuadPart),px,config,owned);
}
StashSearch::NoteOptions noteOptions;
std::wstring searchIconFile;
std::wstring searchExtraSymbols;
ImFont* searchIconFont{};
ImFont* searchLabelFont{};
ImFont* chinesePaletteFont{};
constexpr float kChineseSearchPx=22.f;
ImFont* chineseSearchFont{};

// Only the two palette labels need a hinted bitmap at the actual backbuffer
// size. Pack all sizes together and draw the selected label one texel per pixel.
constexpr int kPaletteMinPx=9,kPaletteMaxPx=19,kPaletteCellW=64,kPaletteCellH=24;
constexpr int kPaletteW=kPaletteCellW*3,kPaletteH=kPaletteCellH*(kPaletteMaxPx-kPaletteMinPx+1);
constexpr unsigned int kPaletteMark=0x50414C33;
struct PaletteInk {int width{},height{},x{},y{};};
using PaletteInkSizes=std::array<std::array<PaletteInk,3>,kPaletteMaxPx-kPaletteMinPx+1>;
PaletteInkSizes paletteInk{};
int paletteRectIndex=-1;

struct PaletteGlyph {
 GLYPHMETRICS metrics{};
 std::array<unsigned char,32*32> gray{};
};

std::vector<unsigned char> BuildPaletteInk(PaletteInkSizes& sizes) {
 std::vector<unsigned char> rgba(static_cast<size_t>(kPaletteW)*kPaletteH*4,255);
 for(size_t i=3;i<rgba.size();i+=4)rgba[i]=0;
 sizes={};
 HDC dc=CreateCompatibleDC(nullptr);
 if(!dc)return {};
 struct LabelFace {std::wstring_view text;const wchar_t* family;const wchar_t* alternate;};
 constexpr LabelFace labels[]{
  {L"默认",L"Microsoft YaHei UI",L"微软雅黑 UI"},
  {L"預設",L"Microsoft YaHei",L"微软雅黑"},
  {L"기본값",L"Malgun Gothic",L"맑은 고딕"},
 };
 MAT2 matrix{{0,1},{0,0},{0,0},{0,1}};
 for(int px=kPaletteMinPx;px<=kPaletteMaxPx;++px){
  for(int lang=0;lang<static_cast<int>(std::size(labels));++lang){
   const auto& label=labels[lang];
   HFONT font=CreateFontW(-px,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
      OUT_TT_ONLY_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,label.family);
   if(!font)continue;
   const HGDIOBJ old=SelectObject(dc,font);
   if(!old||old==HGDI_ERROR){DeleteObject(font);continue;}
   wchar_t family[LF_FACESIZE]{};
   std::array<PaletteGlyph,3> glyphs{};
   int left=INT_MAX,top=INT_MAX,right=INT_MIN,bottom=INT_MIN,pen=0;
   bool valid=GetTextFaceW(dc,LF_FACESIZE,family)>0&&
      (!_wcsicmp(family,label.family)||!_wcsicmp(family,label.alternate));
   for(size_t i=0;valid&&i<label.text.size();++i){
    auto& letter=glyphs[i];
    auto& gm=letter.metrics;
    const auto bytes=GetGlyphOutlineW(dc,label.text[i],GGO_GRAY8_BITMAP,&gm,
        static_cast<DWORD>(letter.gray.size()),letter.gray.data(),&matrix);
    if(bytes==GDI_ERROR||bytes==0||gm.gmBlackBoxX==0||gm.gmBlackBoxY==0){valid=false;break;}
    const int x=pen+gm.gmptGlyphOrigin.x,y=-gm.gmptGlyphOrigin.y;
    left=std::min(left,x);top=std::min(top,y);
    right=std::max(right,x+static_cast<int>(gm.gmBlackBoxX));
    bottom=std::max(bottom,y+static_cast<int>(gm.gmBlackBoxY));
    pen+=gm.gmCellIncX;
   }
   SelectObject(dc,old);
   DeleteObject(font);
   if(!valid||right-left>kPaletteCellW-2||bottom-top>kPaletteCellH-2)continue;
   auto& ink=sizes[px-kPaletteMinPx][lang];
   ink={right-left,bottom-top,lang*kPaletteCellW+1,(px-kPaletteMinPx)*kPaletteCellH+1};
   pen=0;
   for(size_t i=0;i<label.text.size();++i){
    const auto& letter=glyphs[i];
    const auto& gm=letter.metrics;
    const int x=ink.x+pen+gm.gmptGlyphOrigin.x-left,y=ink.y-gm.gmptGlyphOrigin.y-top;
    const unsigned int stride=(gm.gmBlackBoxX+3)&~3u;
    for(unsigned int row=0;row<gm.gmBlackBoxY;++row)
     for(unsigned int col=0;col<gm.gmBlackBoxX;++col){
      auto& alpha=rgba[(static_cast<size_t>(y+row)*kPaletteW+x+col)*4+3];
      alpha=std::max(alpha,static_cast<unsigned char>(std::min(255u,(letter.gray[row*stride+col]*255u+32)/64)));
     }
    pen+=gm.gmCellIncX;
   }
  }
 }
 DeleteDC(dc);
 return rgba;
}

const PaletteInk* PickPaletteInk(const PaletteInkSizes& sizes,int lang,int width,int height) noexcept {
 for(auto size=sizes.rbegin();size!=sizes.rend();++size){
  const auto& ink=(*size)[lang];
  if(ink.width>0&&ink.width<=width-4&&ink.height<=height-2)return &ink;
 }
 return nullptr;
}
constexpr wchar_t firstItemIcon = 0x2500;
constexpr wchar_t lastItemIcon = 0x257F;
std::array<std::atomic_bool, lastItemIcon - firstItemIcon + 1> searchIconLoaded{};
ImFont* noteFace{};
ImFont* noteFallback{};
// Explicit SimSun selects three native note font sizes.
// Other settings use the configured face, with bold YaHei as the default.
bool noteUseCrisp{};

std::wstring SelectedNoteFile(const std::wstring& systemFonts) {
    if (noteOptions.font == L"yahei")
        return systemFonts + (noteOptions.bold ? L"msyhbd.ttc" : L"msyh.ttc");
    if (noteOptions.font == L"segoe")
        return systemFonts + (noteOptions.bold ? L"segoeuib.ttf" : L"segoeui.ttf");
    const auto& file = noteOptions.bold ? noteOptions.boldFont : noteOptions.font;
    if (file.size() < 5 || file[1] != L':' || (file[2] != L'/' && file[2] != L'\\')) return {};
    const wchar_t* extension = file.c_str() + file.size() - 4;
    return !_wcsicmp(extension,L".ttf") || !_wcsicmp(extension,L".ttc") ||
        !_wcsicmp(extension,L".otf") ? file : std::wstring{};
}
ImFont* FindFont(ImFontAtlas* atlas,const char* name){for(auto* font:atlas->Fonts)if(std::strcmp(font->GetDebugName(),name)==0)return font;return nullptr;}
void ContextCreated(const FrameContextV2* f,void*) noexcept {try{
 std::lock_guard<std::mutex> fonts(searchFontMutex);
 ready=false;if(!f||!f->imguiContext){Info("Stash texture: no render context; material renderer unavailable.");return;}
 if(!Decode(2003,ATLAS_W,ATLAS_H)){Info("Stash texture: atlas PNG (2003) decode failed; drawn fallback keeps the grid usable.");return;}
 ImGui::SetCurrentContext(static_cast<ImGuiContext*>(f->imguiContext));auto* atlas=ImGui::GetIO().Fonts;labelFont=FindFont(atlas,"StashCrisp18");largeFont=FindFont(atlas,"StashCrisp22");
 wchar_t windows[MAX_PATH]{};GetWindowsDirectoryW(windows,MAX_PATH);std::wstring path=std::wstring(windows)+LR"(\Fonts\msyhbd.ttc)";
 auto add=[&](const char* name,float size,const ImWchar* ranges){ImFontConfig c{};strcpy_s(c.Name,name);c.OversampleH=1;c.OversampleV=1;c.PixelSnapH=true;c.RasterizerMultiply=1.05f;return LoadFont(atlas,path,size,&c,ranges);};
 if(!labelFont)labelFont=add("StashCrisp18",18.f,atlas->GetGlyphRangesChineseFull());
 if(!largeFont)largeFont=add("StashCrisp22",22.f,atlas->GetGlyphRangesChineseSimplifiedCommon());
 // The search input has to cover traditional glyphs at the large size without
 // expanding the 18 px atlas or switching the whole line back to it.
 const auto& configLanguage=StashUi::ConfiguredLanguage();
 chineseSearchFont=nullptr;
 if(!configLanguage||StashUi::IsChinese(*configLanguage)){
  chineseSearchFont=FindFont(atlas,"StashChineseSearch22");
  if(!chineseSearchFont)chineseSearchFont=add("StashChineseSearch22",kChineseSearchPx,atlas->GetGlyphRangesChineseFull());
 }
 if(!labelFont)labelFont=ImGui::GetFont();if(!largeFont)largeFont=labelFont;
 // Page numbers retain the original bold YaHei face.
 // Choose the nearest native font size from 18, 21 and 24 px.
 const std::wstring yaheiBold=std::wstring(windows)+LR"(\Fonts\msyhbd.ttc)";
 // Use the serif notes face only when note_font is explicitly set to simsun.
 const std::wstring simsun=std::wstring(windows)+LR"(\Fonts\simsun.ttc)";
 auto addFixed=[&](const char* name,const std::wstring& file,float size,const ImWchar* ranges,float bright=1.0f){
  if(auto* prior=FindFont(atlas,name))return prior;
  ImFontConfig c{};strcpy_s(c.Name,name);c.OversampleH=1;c.OversampleV=1;c.PixelSnapH=true;c.RasterizerMultiply=bright;
  return LoadFont(atlas,file,size,&c,ranges);};
 static const ImWchar paletteGlyphs[]{0x8A2D,0x8A2D,0x8BA4,0x8BA4,0x9810,0x9810,0x9ED8,0x9ED8,0};
 chinesePaletteFont = addFixed("StashPaletteChinese19",std::wstring(windows)+LR"(\Fonts\msyh.ttc)",StashSearch::kChinesePaletteFontSize,paletteGlyphs);
 // Common Unicode symbols and locally supplied MOD glyphs are loaded into
 // the search font only, so configured page note fonts remain independent.
 static const ImWchar commonSymbols[]{
  0x00A0,0x00FF, 0x2000,0x206F, 0x2070,0x209F, 0x20A0,0x20CF,
  0x2100,0x214F, 0x2150,0x218F, 0x2190,0x23FF, 0x2460,0x27BF,
  0x27F0,0x2BFF, 0x3000,0x303F, 0xFE10,0xFE6F, 0xFF00,0xFFEF, 0
 };
 static const ImWchar modSymbols[]{
  firstItemIcon,lastItemIcon, 0x3131,0x319C, 0xE000,0xE036, 0xE038,0xF8FF, 0
 };
 ImFontGlyphRangesBuilder mods;
 mods.AddRanges(modSymbols);
 for (wchar_t ch : searchExtraSymbols)
  if (ch >= 0x20 && ch != 0xE037 && !(ch >= 0xD800 && ch <= 0xDFFF)) mods.AddChar(static_cast<ImWchar>(ch));
 ImVector<ImWchar> modRanges;
 mods.BuildRanges(&modRanges);
 searchIconFont = searchIconFile.empty() ? nullptr : addFixed("StashSearchIcons21", searchIconFile, 26.f, modRanges.Data);
 searchLabelFont = FindFont(atlas, "StashSearchText21");
 if (!searchLabelFont) {
  searchLabelFont = addFixed("StashSearchText21", yaheiBold, 18.f, atlas->GetGlyphRangesChineseFull(), 1.05f);
  if (searchLabelFont) {
   const auto merge = [&](const std::wstring& file, const ImWchar* ranges) {
    ImFontConfig config{};
    config.MergeMode = true;
    config.DstFont = searchLabelFont;
    config.OversampleH = config.OversampleV = 1;
    config.PixelSnapH = true;
    LoadFont(atlas, file, 18.f, &config, ranges);
   };
   if (searchIconFont) merge(searchIconFile, modRanges.Data);
   const auto fontDirectory = std::wstring(windows) + LR"(\Fonts\)";
   const auto language = StashUi::CurrentLanguage();
   if (language == StashUi::Language::Japanese)
    merge(fontDirectory + L"YuGothR.ttc", atlas->GetGlyphRangesJapanese());
   if (language == StashUi::Language::Korean)
    merge(fontDirectory + L"malgun.ttf", atlas->GetGlyphRangesKorean());
   if (language == StashUi::Language::Russian)
    merge(fontDirectory + L"segoeui.ttf", atlas->GetGlyphRangesCyrillic());
   ImFontGlyphRangesBuilder uiGlyphs;
   for (const auto& labels : StashUi::translations) {
    const auto addText = [&](std::wstring_view text) {
     for (const wchar_t ch : text) uiGlyphs.AddChar(static_cast<ImWchar>(ch));
    };
    for (auto label : {labels.search, labels.preview, labels.defaultColor, labels.personal, labels.shared,
                       labels.set, labels.unknownName, labels.baseProperties, labels.propertiesUnavailable,
                       labels.ethereal}) addText(label);
    for (auto label : labels.searchStatus) addText(label);
   }
   ImVector<ImWchar> uiRanges;
   uiGlyphs.BuildRanges(&uiRanges);
   merge(fontDirectory + L"YuGothR.ttc", uiRanges.Data);
   merge(fontDirectory + L"malgun.ttf", uiRanges.Data);
   merge(fontDirectory + L"segoeui.ttf", uiRanges.Data);
   ImFontGlyphRangesBuilder symbols;
   symbols.AddRanges(commonSymbols);
   for (wchar_t ch : searchExtraSymbols)
    if (ch >= 0x20 && ch != 0xE037 && !(ch >= 0xD800 && ch <= 0xDFFF))
     symbols.AddChar(static_cast<ImWchar>(ch));
   ImVector<ImWchar> ranges;
   symbols.BuildRanges(&ranges);
   merge(yaheiBold, ranges.Data);
   merge(std::wstring(windows) + LR"(\Fonts\seguisym.ttf)", ranges.Data);
  }
 }
 if (!searchLabelFont) searchLabelFont = labelFont;
 for (auto& icon : searchIconLoaded) icon.store(false, std::memory_order_relaxed);
 static const ImWchar numRanges[]={0x0020,0x007E,0};
 numFont =addFixed("StashNumYH18",yaheiBold,18.f,numRanges,1.05f);
 numFontM=addFixed("StashNumYH21",yaheiBold,21.f,numRanges,1.05f);
 numFontL=addFixed("StashNumYH24",yaheiBold,24.f,numRanges,1.05f);
 // Rasterize note fonts at 12, 15 and 18 px.
 // Resampling a small bitmap up to 15 px blurs thin strokes.
 // Choose the nearest raster size rather than upscaling.
 // Slightly brighten strokes in the smallest SimSun size.
 const ImWchar* noteRanges=atlas->GetGlyphRangesChineseSimplifiedCommon();
 noteFont =addFixed("StashNote12",simsun,12.f,noteRanges,1.20f);
 noteFontM=addFixed("StashNote15",simsun,15.f,noteRanges,1.16f);
 noteFontL=addFixed("StashNote18",simsun,18.f,noteRanges,1.10f);
 if(!numFont)numFont=labelFont;
 if(!numFontM)numFontM=numFont;
 if(!numFontL)numFontL=numFontM;
 if(!noteFont)noteFont=labelFont;
 if(!noteFontM)noteFontM=noteFont;
 if(!noteFontL)noteFontL=noteFontM;
 noteFace=nullptr;
 noteFallback=nullptr;
 noteUseCrisp=noteOptions.font==L"simsun";
 if (!noteUseCrisp && (noteOptions.font != L"yahei" || !noteOptions.bold || noteOptions.pixelSize != 0)) {
    const auto systemFonts=std::wstring(windows)+LR"(\Fonts\)";
    const auto file=SelectedNoteFile(systemFonts);
    const auto fallback=systemFonts+(noteOptions.bold?L"msyhbd.ttc":L"msyh.ttc");
    const float rasterSize=static_cast<float>(std::max(22,noteOptions.pixelSize));
    auto addNote=[&](const std::wstring& fontFile) {
        // Atlas entries survive client detach. Name identifies the exact style and path.
        const auto key=std::hash<std::wstring>{}(fontFile);
        ImFontConfig c{};
        std::snprintf(c.Name,sizeof(c.Name),"StashNote-%zx-%d",key,static_cast<int>(rasterSize));
        if(auto* prior=FindFont(atlas,c.Name))return prior;
        c.OversampleH=1;c.OversampleV=1;c.PixelSnapH=true;
        return LoadFont(atlas,fontFile,rasterSize,&c,atlas->GetGlyphRangesChineseFull());
    };
    if(!file.empty())noteFace=addNote(file);
    if(!noteFace || file!=fallback)noteFallback=addNote(fallback);
    if(!noteFace)Info("Stash grid: requested note font unavailable; using the matching YaHei face when available.");
 }
 rectIndex=-1;
 for(int i=0;i<atlas->CustomRects.Size;++i){const auto& r=atlas->CustomRects[i];
  if(r.Width!=ATLAS_W||r.Height!=ATLAS_H||r.Font!=nullptr)continue;
  if(r.GlyphID==Mark){rectIndex=i;break;}}
 if(rectIndex<0){rectIndex=atlas->AddCustomRectRegular(ATLAS_W,ATLAS_H);if(rectIndex<0)return;atlas->GetCustomRectByIndex(rectIndex)->GlyphID=Mark;}
 // Register the classic material rectangle before retrieving atlas pixels.
 // Adding a custom rectangle may repack the atlas and invalidate pixel pointers.
 matRectIndex=-1;
 for(int i=0;i<atlas->CustomRects.Size;++i){const auto& r=atlas->CustomRects[i];
  if(r.Width!=MAT_W||r.Height!=MAT_H||r.Font!=nullptr)continue;
  if(r.GlyphID==MarkMat){matRectIndex=i;break;}}
 if(matRectIndex<0){matRectIndex=atlas->AddCustomRectRegular(MAT_W,MAT_H);if(matRectIndex>=0)atlas->GetCustomRectByIndex(matRectIndex)->GlyphID=MarkMat;}
 // Register the darkred search strip before retrieving pixels.
 beamRectIndex=-1;
 for(int i=0;i<atlas->CustomRects.Size;++i){const auto& r=atlas->CustomRects[i];
  if(r.Width!=BEAM_W||r.Height!=BEAM_H||r.Font!=nullptr)continue;
  if(r.GlyphID==MarkBeam){beamRectIndex=i;break;}}
 if(beamRectIndex<0){beamRectIndex=atlas->AddCustomRectRegular(BEAM_W,BEAM_H);if(beamRectIndex>=0)atlas->GetCustomRectByIndex(beamRectIndex)->GlyphID=MarkBeam;}
 ultraRectIndex=-1;
 const bool haveUltra=Decode(2014,ULTRA_W,ULTRA_H,&ultraRgba);
 if(haveUltra){
  for(int i=0;i<atlas->CustomRects.Size;++i){const auto& r=atlas->CustomRects[i];
   if(r.Width==ULTRA_W&&r.Height==ULTRA_H&&r.Font==nullptr&&r.GlyphID==MarkUltra){ultraRectIndex=i;break;}}
  if(ultraRectIndex<0){
   ultraRectIndex=atlas->AddCustomRectRegular(ULTRA_W,ULTRA_H);
   if(ultraRectIndex>=0)atlas->GetCustomRectByIndex(ultraRectIndex)->GlyphID=MarkUltra;
  }
 }
 auto palettePixels=BuildPaletteInk(paletteInk);
 paletteRectIndex=-1;
 if(!palettePixels.empty()){
  for(int i=0;i<atlas->CustomRects.Size;++i){
   const auto& rect=atlas->CustomRects[i];
   if(rect.Font==nullptr&&rect.Width==kPaletteW&&rect.Height==kPaletteH&&rect.GlyphID==kPaletteMark){
    paletteRectIndex=i;break;
   }
  }
  if(paletteRectIndex<0){
   paletteRectIndex=atlas->AddCustomRectRegular(kPaletteW,kPaletteH);
   if(paletteRectIndex>=0)atlas->GetCustomRectByIndex(paletteRectIndex)->GlyphID=kPaletteMark;
  }
 }
 const bool haveMat=Decode(2001,MAT_W,MAT_H,&matRgba)&&matRgba.size()==size_t(MAT_W)*MAT_H*4;
 const bool haveBeam=Decode(2013,BEAM_W,BEAM_H,&beamRgba)&&beamRgba.size()==size_t(BEAM_W)*BEAM_H*4;
 unsigned char* pixels{};int width{},height{};atlas->GetTexDataAsRGBA32(&pixels,&width,&height);
 if(!pixels)return;
 if(paletteRectIndex>=0){
  const auto* r=atlas->GetCustomRectByIndex(paletteRectIndex);
  if(!r||!r->IsPacked()||r->X+kPaletteW>width||r->Y+kPaletteH>height)paletteRectIndex=-1;
  else for(int y=0;y<kPaletteH;++y)
   std::memcpy(pixels+(static_cast<size_t>(r->Y+y)*width+r->X)*4,
       palettePixels.data()+static_cast<size_t>(y)*kPaletteW*4,kPaletteW*4);
 }
 if (searchIconFont) {
  size_t available = 0;
  for (wchar_t ch = firstItemIcon; ch <= lastItemIcon; ++ch) {
   const auto* glyph = searchIconFont->FindGlyphNoFallback(static_cast<ImWchar>(ch));
   const bool hasGlyph = glyph && glyph->Visible;
   searchIconLoaded[ch - firstItemIcon].store(hasGlyph, std::memory_order_relaxed);
   available += hasGlyph;
  }
  if (available || searchIconFont->FindGlyphNoFallback(0x3195))
   Info("Stash grid: installed MOD item icons loaded into the shared color atlas.");
 }
 {auto* r=atlas->GetCustomRectByIndex(rectIndex);
  if(!r||!r->IsPacked()||r->X+ATLAS_W>width||r->Y+ATLAS_H>height){rectIndex=-1;atlasPacked=false;ready=true;Info("Stash texture: atlas rect was not packed into the font atlas; drawn fallback keeps the grid.");return;}
  for(int y=0;y<ATLAS_H;++y)std::memcpy(pixels+(static_cast<size_t>(r->Y+y)*width+r->X)*4,rgba.data()+static_cast<size_t>(y)*ATLAS_W*4,size_t(ATLAS_W)*4);
  atlasX=r->X;atlasY=r->Y;}
 // Use the classic tile fallback if the separate material does not pack.
 matPacked=false;
 if(haveMat&&matRectIndex>=0){auto* m=atlas->GetCustomRectByIndex(matRectIndex);
  if(m&&m->IsPacked()&&m->X+MAT_W<=width&&m->Y+MAT_H<=height){
   for(int y=0;y<MAT_H;++y)std::memcpy(pixels+(static_cast<size_t>(m->Y+y)*width+m->X)*4,matRgba.data()+static_cast<size_t>(y)*MAT_W*4,size_t(MAT_W)*4);
   matX=m->X;matY=m->Y;matPacked=true;}}
 if(!matPacked){matRectIndex=-1;Info("Stash texture: original iron material (2001) unavailable; classic falls back to the baked atlas tiles.");}
 beamPacked=false;
 if(haveBeam&&beamRectIndex>=0){auto* b=atlas->GetCustomRectByIndex(beamRectIndex);
  if(b&&b->IsPacked()&&b->X+BEAM_W<=width&&b->Y+BEAM_H<=height){
   for(int y=0;y<BEAM_H;++y)std::memcpy(pixels+(static_cast<size_t>(b->Y+y)*width+b->X)*4,beamRgba.data()+static_cast<size_t>(y)*BEAM_W*4,size_t(BEAM_W)*4);
   beamX=b->X;beamY=b->Y;beamPacked=true;}}
 if(!beamPacked){beamRectIndex=-1;Info("Stash texture: search-box beam strip (2013) unavailable; darkred keeps the hand-drawn slot.");}
 ultraPacked=false;
 if(haveUltra&&ultraRectIndex>=0){auto* u=atlas->GetCustomRectByIndex(ultraRectIndex);
  if(u&&u->IsPacked()&&u->X+ULTRA_W<=width&&u->Y+ULTRA_H<=height){
   for(int y=0;y<ULTRA_H;++y)std::memcpy(pixels+(static_cast<size_t>(u->Y+y)*width+u->X)*4,ultraRgba.data()+static_cast<size_t>(y)*ULTRA_W*4,size_t(ULTRA_W)*4);
   ultraX=u->X;ultraY=u->Y;ultraPacked=true;
  }
 }
 if(!ultraPacked)Info("Stash texture: darkred-ultra material unavailable; using darkred-lite tiles.");
 atlasW=width;atlasH=height;atlasPacked=true;ready=true;
 if(!loggedMaterial){
  char line[224]{};
  std::snprintf(line,sizeof(line),"Stash texture 0.4.23: pixel atlas (2003) packed at font-atlas %dx%d; darkred 1 quad per cell; classic = original 2001 material nine-slice (%s); darkred search box = beam strip (2013) %s; note faces %s/%s/%s.",
   width,height,matPacked?"192x144 inset 9":"fallback",beamPacked?"390x38":"fallback",noteFont?"12":"--",noteFontM?"15":"--",noteFontL?"18":"--");
  Info(line);loggedMaterial=true;}
 }catch(...){ready=false;Info("Stash texture: atlas preparation failed.");}}
void ContextDestroying(const FrameContextV2*,void*) noexcept {StashEarly::Invalidate();std::lock_guard<std::mutex> fonts(searchFontMutex);ready=false;searchIconFont=nullptr;searchLabelFont=nullptr;labelFont=nullptr;largeFont=nullptr;numFont=nullptr;numFontM=nullptr;numFontL=nullptr;noteFont=nullptr;noteFontM=nullptr;noteFontL=nullptr;noteFace=nullptr;noteFallback=nullptr;matRectIndex=-1;matPacked=false;matRgba.clear();beamRectIndex=-1;beamPacked=false;beamRgba.clear();ultraRectIndex=-1;ultraPacked=false;ultraRgba.clear();}
void HostStopped(void*) noexcept {ready=false;retry=true;}
bool ValidAtlas(){
 if(!atlasPacked)return true;   // Procedural painting requires no packed data to validate.
 auto* a=ImGui::GetIO().Fonts;
 if(a->TexWidth!=atlasW||a->TexHeight!=atlasH)return false;
 if(rectIndex<0||rectIndex>=a->CustomRects.Size||rgba.size()!=size_t(ATLAS_W)*ATLAS_H*4)return false;
 const auto& r=a->CustomRects[rectIndex];
 if(!r.IsPacked()||r.GlyphID!=Mark||r.X!=atlasX||r.Y!=atlasY)return false;
 if(matPacked){
  if(matRectIndex<0||matRectIndex>=a->CustomRects.Size)return false;
  const auto& m=a->CustomRects[matRectIndex];
  if(!m.IsPacked()||m.GlyphID!=MarkMat||m.X!=matX||m.Y!=matY)return false;}
 if(beamPacked){
  if(beamRectIndex<0||beamRectIndex>=a->CustomRects.Size)return false;
  const auto& b=a->CustomRects[beamRectIndex];
  if(!b.IsPacked()||b.GlyphID!=MarkBeam||b.X!=beamX||b.Y!=beamY)return false;}
 if(ultraPacked){
  if(ultraRectIndex<0||ultraRectIndex>=a->CustomRects.Size)return false;
  const auto& u=a->CustomRects[ultraRectIndex];
  if(!u.IsPacked()||u.GlyphID!=MarkUltra||u.X!=ultraX||u.Y!=ultraY)return false;
  if(a->TexPixelsRGBA32){
   const auto* sample=reinterpret_cast<const unsigned char*>(a->TexPixelsRGBA32)+(static_cast<size_t>(u.Y+PAD+TILE_H/2)*a->TexWidth+u.X+PAD+TILE_W/2)*4;
   if(std::memcmp(sample,ultraRgba.data()+(static_cast<size_t>(PAD+TILE_H/2)*ULTRA_W+PAD+TILE_W/2)*4,4)!=0)return false;
  }
 }
 if(a->TexPixelsRGBA32){
  auto* p=reinterpret_cast<unsigned char*>(a->TexPixelsRGBA32)+(static_cast<size_t>(r.Y+TILE_H/2)*a->TexWidth+r.X+TILE_W/2)*4;
  if(std::memcmp(p,rgba.data()+(static_cast<size_t>(TILE_H/2)*ATLAS_W+TILE_W/2)*4,4)!=0)return false;
 }
 return true;
}
void BeforeFrame(const FrameContextV2* f,void*) noexcept {if(!ready||!f||!f->imguiContext)return;ImGui::SetCurrentContext(static_cast<ImGuiContext*>(f->imguiContext));if(!ValidAtlas()){ready=false;retry=true;}}
bool HasGlyphs(std::wstring_view s,ImFont* font=nullptr){if(!font)font=labelFont;for(wchar_t c:s)if((c>=0xD800&&c<=0xDFFF)||(!font->FindGlyphNoFallback(static_cast<ImWchar>(c))&&c!=L'\n'&&c!=L'\r'))return false;return true;}
ImFont* PickFont(float maximum,std::wstring_view text,bool note=false){
 if(note&&noteFace&&HasGlyphs(text,noteFace))return noteFace;
 if(note&&noteFallback&&HasGlyphs(text,noteFallback))return noteFallback;
 ImFont* best{};
 for(ImFont* f:{largeFont,labelFont,noteFontL,noteFontM,noteFont,numFont})
  if(f&&f->FontSize<=maximum&&HasGlyphs(text,f)&&(!best||f->FontSize>best->FontSize))best=f;
 if(best)return best;
 ImFont* smallest{};
 for(ImFont* f:{numFont,noteFont,noteFontM,noteFontL,labelFont,largeFont})
  if(f&&HasGlyphs(text,f)&&(!smallest||f->FontSize<smallest->FontSize))smallest=f;
 return smallest?smallest:labelFont;
}
// Iron palette values follow the sampled vertical profile of the reference.
// The profile runs from the lit lip through the recessed face to the lower edge.
struct PlateLook {
 ImU32 rim{},rimTop{},ledge{},seam{},edgeIn{};
 ImU32 faceA{},faceB{},faceC{},footShade{},footRim{};
 ImU32 blood{},bloodDim{},bloodWash{},hoverWash{};
 ImU32 ink{},inkSel{},note{},inkShadow{};
 ImU32 selA{},selB{},selEdge{},gold{},goldLit{};
 bool recessed{true};   // Darkred is recessed; classic is raised and edged in gold.
 bool dark{true};       // Select the upper or lower half of the atlas.
 ImU32 outer{},floor{},slotBody{},slotLip{},slotInner{},slotFace{},rivet{},rivetLit{},focusWash{},focusEdge{};
};
struct Painter {
 ImDrawList* d{};ImTextureID texture{};float sx=1,sy=1;
 ImU32 ink=IM_COL32(238,231,210,255);   // Text ink is selected by the active skin.
 ImU32 shadow=0;                        // A nonzero value adds a one-pixel shadow to sharpen the text edge.
 ImVec2 P(float x,float y)const{return {std::round(x*sx),std::round(y*sy)};}
 void Fill(const IntRect& r,ImU32 c){d->AddRectFilled(P(static_cast<float>(r.x),static_cast<float>(r.y)),P(static_cast<float>(r.x+r.width),static_cast<float>(r.y+r.height)),c);}
 // Snap the iron edges to the display pixel grid for crisp one-pixel strokes.
 struct Pix {int l{},t{},r{},b{};bool ok()const{return r-l>5&&b-t>7;}int w()const{return r-l;}int h()const{return b-t;}};
 Pix Q(const IntRect& r)const{
  Pix p;if(!r.IsValid())return p;
  p.l=static_cast<int>(std::lround(static_cast<float>(r.x)*sx));p.t=static_cast<int>(std::lround(static_cast<float>(r.y)*sy));
  p.r=static_cast<int>(std::lround(static_cast<float>(r.x+r.width)*sx));p.b=static_cast<int>(std::lround(static_cast<float>(r.y+r.height)*sy));
  return p;}
 void Box(int l,int t,int r,int b,ImU32 c){if(r>l&&b>t)d->AddRectFilled(ImVec2(static_cast<float>(l),static_cast<float>(t)),ImVec2(static_cast<float>(r),static_cast<float>(b)),c);}
 void LineH(int l,int r,int y,ImU32 c){Box(l,y,r,y+1,c);}
 void LineV(int x,int t,int b,ImU32 c){Box(x,t,x+1,b,c);}
 static unsigned Mix(unsigned v){v^=v>>16;v*=0x7feb352dU;v^=v>>15;v*=0x846ca68bU;v^=v>>16;return v;}
 static ImU32 Lerp(ImU32 a,ImU32 b,float t){
  t=std::clamp(t,0.f,1.f);
  auto ch=[&](int sh){return static_cast<int>(std::lround(((a>>sh)&0xff)*(1-t)+((b>>sh)&0xff)*t));};
  return IM_COL32(ch(0),ch(8),ch(16),255);}
 static ImU32 Alpha(ImU32 base,int a){return (base&0x00ffffffU)|(static_cast<unsigned>(std::clamp(a,0,255))<<24);}

 // Paint a tile with one quad.
 void Tile(int l,int t,int r,int b,int index,bool dark){
  if(!atlasPacked||rectIndex<0||!texture||r<=l||b<=t)return;
  if(index<0||index>=TILE_COLS*TILE_ROWS)index=0;
  const int col=index%TILE_COLS,row=index/TILE_COLS;
  const int oy=(dark?0:TILE_ROWS)*SLOT_H;
  if(atlasW<=0||atlasH<=0)return;
  // Offset UVs into the packed rectangle and avoid the padding around the tile.
  const int sx0=atlasX+col*SLOT_W+PAD,sy0=atlasY+oy+row*SLOT_H+PAD;
  const float u0=float(sx0)/atlasW,u1=float(sx0+TILE_W)/atlasW;
  const float v0=float(sy0)/atlasH,v1=float(sy0+TILE_H)/atlasH;
  d->AddImage(texture,ImVec2(static_cast<float>(l),static_cast<float>(t)),
   ImVec2(static_cast<float>(r),static_cast<float>(b)),ImVec2(u0,v0),ImVec2(u1,v1));
 }
// Classic material uses the original nine-slice sampling and colors.
// Compute the logical inset before scaling and rounding to display pixels.
// Repeat 48-unit interior strips for wide controls such as the search box.
void MatTile(const IntRect& r,bool edgesOnly){
 if(!matPacked||matRectIndex<0||!texture||!r.IsValid())return;
 if(atlasW<=0||atlasH<=0)return;
 const float rw=static_cast<float>(r.width),rh=static_cast<float>(r.height);
 const float bd=std::min(4.f,std::min(rw,rh)/4.f);
 if(bd<=0.f)return;
 const float xs[4]={static_cast<float>(r.x),r.x+bd,r.x+rw-bd,static_cast<float>(r.x+rw)};
 const float ys[4]={static_cast<float>(r.y),r.y+bd,r.y+rh-bd,static_cast<float>(r.y+rh)};
 const float us[4]={float(matX)/atlasW,float(matX+MAT_INSET)/atlasW,float(matX+MAT_W-MAT_INSET)/atlasW,float(matX+MAT_W)/atlasW};
 const float vs[4]={float(matY)/atlasH,float(matY+MAT_INSET)/atlasH,float(matY+MAT_H-MAT_INSET)/atlasH,float(matY+MAT_H)/atlasH};
 for(int j=0;j<3;++j)for(int i=0;i<3;++i){
  if(edgesOnly&&i==1&&j==1)continue;
  if(i==1&&j==1&&rw>rh*4.f){
   for(float left=xs[1];left<xs[2];left+=48.f){
    const float span=std::min(48.f,xs[2]-left);
    if(span<=0.f)continue;
    d->AddImage(texture,P(left,ys[1]),P(left+span,ys[2]),
     ImVec2(float(matX+48)/atlasW,float(matY+36)/atlasH),
     ImVec2(float(matX+48+96.f*span/48.f)/atlasW,float(matY+108)/atlasH));
   }
   continue;
  }
  if(xs[i+1]<=xs[i]||ys[j+1]<=ys[j])continue;
  d->AddImage(texture,P(xs[i],ys[j]),P(xs[i+1],ys[j+1]),ImVec2(us[i],vs[j]),ImVec2(us[i+1],vs[j+1]));
 }
}
// States: normal, hovered or selected; use the atlas when ready.
void UltraPlate(const IntRect& rect,bool selected,unsigned seed){
 const Pix p=Q(rect);
 if(!p.ok())return;
 const int index=selected?ULTRA_IDLE_TILES:static_cast<int>(Mix(seed)%ULTRA_IDLE_TILES);
 const int x=ultraX+(index%ULTRA_COLS)*SLOT_W+PAD,y=ultraY+(index/ULTRA_COLS)*SLOT_H+PAD;
 d->AddImage(texture,{float(p.l),float(p.t)},{float(p.r),float(p.b)},
  {float(x)/atlasW,float(y)/atlasH},{float(x+TILE_W)/atlasW,float(y+TILE_H)/atlasH});
 }
 void Plate(const IntRect& rect,const PlateLook& k,int state,unsigned seed){
 // Classic adds a translucent highlight and a thin gold line on selection.
 // Its selected tile keeps the original iron background.
 if(!k.dark&&matPacked){
  if(!rect.IsValid())return;
  MatTile(rect,false);
  if(state==2){
   Fill(IntRect{rect.x+4,rect.y+4,rect.width-8,rect.height-8},IM_COL32(145,115,57,68));
   d->AddRect(P(float(rect.x+2),float(rect.y+2)),
              P(float(rect.x+rect.width-2),float(rect.y+rect.height-2)),IM_COL32(180,151,91,255));
  }else if(state==1){
   Fill(IntRect{rect.x+4,rect.y+4,rect.width-8,rect.height-8},IM_COL32(195,188,162,20));
  }
  return;
 }
 if(atlasPacked&&rectIndex>=0&&rgba.size()==size_t(ATLAS_W)*ATLAS_H*4){
   const Pix p=Q(rect);if(!p.ok())return;
   const int index=state==2?9:(state==1?8:static_cast<int>(Mix(seed)%8u));
   Tile(p.l,p.t,p.r,p.b,index,k.dark);
   return;
  }
  PlateDrawn(rect,k,state,seed);
 }
 // Procedural fallback for the same normal, hovered and selected states.
 // Draw the upper lip, ledge, inset, face gradient and lower lip in order.
 void PlateDrawn(const IntRect& rect,const PlateLook& k,int state,unsigned seed){
  const Pix p=Q(rect);if(!p.ok())return;
  const int w=p.w(),h=p.h();
  const bool sel=(state==2);
  const int ledge=std::clamp(h/12,1,4);
  const int yTop=p.t+ledge+2,yBot=p.b-2;
  if(yBot-yTop<3)return;
  const int bands=yBot-yTop;
  for(int i=0;i<bands;++i){
   const int y=yTop+i;const float t=bands>1?static_cast<float>(i)/static_cast<float>(bands-1):0.f;
   ImU32 c;
   if(sel)c=Lerp(k.selA,k.selB,std::pow(t,0.85f));
   else if(t<0.45f)c=Lerp(k.faceA,k.faceB,t/0.45f);
   else c=Lerp(k.faceB,k.faceC,(t-0.45f)/0.55f);
   if(state==1&&!sel)c=Lerp(c,k.hoverWash,0.18f);
   Box(p.l+1,y,p.r-1,y+1,c);
  }
  if(!k.recessed&&!sel){
   // Raised classic tiles catch light at the top left and shade the bottom right.
   Box(p.l+1,yTop,p.l+2,yBot,k.rimTop);
   Box(p.l+1,yTop,p.r-1,yTop+1,k.rimTop);
   Box(p.l+1,yBot-1,p.r-1,yBot,k.footShade);
   Box(p.r-2,yTop,p.r-1,yBot,k.footShade);
   if(p.w()>14&&p.h()>14){
    const int gx0=p.l+3,gy0=yTop+2,gx1=p.r-4,gy1=yBot-3;int dash=0;
    for(int x=gx0;x<=gx1;++x){++dash;if(dash%5!=3)LineH(x,x+1,gy0,k.gold),LineH(x,x+1,gy1,k.gold);}
    dash=1;
    for(int y=gy0;y<=gy1;++y){++dash;if(dash%5!=3)LineV(gx0,y,y+1,k.gold),LineV(gx1,y,y+1,k.gold);}
   }
  }
  // Upper lip, ledge and inset shadow.
  Box(p.l,p.t,p.r,p.t+1,k.rimTop);
  Box(p.l,p.t+1,p.r,p.t+1+ledge,k.ledge);
  Box(p.l+1,p.t+ledge+1,p.r-1,p.t+ledge+2,k.seam);
  // Vertical lips.
  Box(p.l,p.t+1,p.l+1,p.b-1,k.rim);
  Box(p.r-1,p.t+1,p.r,p.b-1,k.rim);
  Box(p.l+1,yTop,p.l+2,yBot,k.edgeIn);
  Box(p.r-2,yTop,p.r-1,yBot,k.edgeIn);
  // Lower lip.
  Box(p.l,p.b-2,p.r,p.b-1,k.footShade);
  Box(p.l,p.b-1,p.r,p.b,k.footRim);
  unsigned s=Mix(seed|0x51ed270bU);
  auto rnd=[&](){s^=s<<13;s^=s>>17;s^=s<<5;return s;};
  if(sel){
   // Darken the chalcedony sides and finish with a broken gold outline.
   Box(p.l+1,yTop,p.l+2,yBot,k.selEdge);
   Box(p.r-2,yTop,p.r-1,yBot,k.selEdge);
   const int gx0=p.l+2,gy0=p.t+ledge+1,gx1=p.r-3,gy1=p.b-3;
   if(gx1>gx0&&gy1>gy0){
    int dash=0;
    for(int x=gx0;x<=gx1;++x){++dash;if(dash%5==1||dash%5==2){
     LineH(x,x+1,gy0,dash%11==0?k.goldLit:k.gold);
     LineH(x,x+1,gy1,k.gold);}}
    dash=2;
    for(int y=gy0;y<=gy1;++y){++dash;if(dash%5==1||dash%5==2){
     LineV(gx0,y,y+1,k.gold);
     LineV(gx1,y,y+1,dash%13==0?k.goldLit:k.gold);}}
   }
  }else{
   // Add intermittent red streaks and subtle red shading under the upper edge.
   for(int i=0;i<3;++i)Box(p.l+1,yTop+i,p.r-1,yTop+i+1,Alpha(k.bloodWash,16-i*5));
   const int streaks=2+static_cast<int>(rnd()%3U);
   for(int i=0;i<streaks;++i){
    const int bx=p.l+3+static_cast<int>(rnd()%static_cast<unsigned>(std::max(1,w-7)));
    int len=5+static_cast<int>(rnd()%8U);len=std::min(len,(h*2)/5);
    int shift=0;
    for(int j=0;j<len;++j){
     if(rnd()%5U==0){shift=1-shift;continue;}
     const int a=static_cast<int>(58.f*(1.f-std::pow(static_cast<float>(j)/static_cast<float>(len),0.8f)));
     const int px=bx+shift;if(px>=p.r-1)continue;
     const int y=yTop+j;if(y>=yBot)continue;
     Box(px,y,px+1,y+1,Alpha(k.blood,a));
     if(rnd()%3U==0)Box(px+1,y,px+2,y+1,Alpha(k.bloodDim,a/2));
    }
   }
  }
 }

 // Search box fallback: a recessed iron slot with corner rivets.
 void Slot(const IntRect& rect,const PlateLook& look,bool focused,bool rivets){
  const Pix p=Q(rect);if(!p.ok())return;
  const int w=p.w(),h=p.h(),x0=p.l,x1=p.r,y0=p.t,y1=p.b;
  Box(x0,y0,x1,y1,look.outer);
  Box(x0+1,y0+1,x1-1,y1-1,look.slotBody);
  LineH(x0+1,x1-1,y0+1,look.slotLip);
  LineV(x0+1,y0+1,y1-1,look.slotLip);
  LineH(x0+1,x1-1,y1-2,look.floor);
  LineV(x1-2,y0+1,y1-1,look.floor);
  Box(x0+1,y0+1,x1-1,y0+3,IM_COL32(0,0,0,120));
  Box(x0+1,y0+1,x0+3,y1-1,IM_COL32(0,0,0,104));
  if(h>10){LineH(x0+3,x1-3,y0+3,look.slotInner);Box(x0+3,y0+3,x1-3,y1-3,look.slotInner);Box(x0+4,y0+4,x1-4,y1-4,look.slotFace);}
  if(rivets&&w>40&&h>16){
   const int rr=1;
   auto rivet=[&](int cx,int cy){
    Box(cx-rr-1,cy-rr-1,cx+rr+1,cy+rr+1,IM_COL32(8,6,5,220));
    Box(cx-rr,cy-rr,cx+rr,cy+rr,look.rivet);
    Box(cx-rr,cy-rr,cx+rr-1,cy+rr-1,look.rivetLit);
   };
   rivet(x0+4,y0+3);rivet(x1-5,y0+3);rivet(x0+4,y1-4);rivet(x1-5,y1-4);
  }
  if(focused){Box(x0,y0,x1,y1,look.focusWash);LineH(x0+1,x1-1,y0+1,look.focusEdge);LineH(x0+1,x1-1,y1-2,look.focusEdge);LineV(x0+1,y0+1,y1-1,look.focusEdge);LineV(x1-2,y0+1,y1-1,look.focusEdge);}
 }

 // Darkred search uses the full beam strip.
// Highlights and end fades are baked into the texture.
// Focus is indicated by a subtle warm-red overlay.
void Beam(const IntRect& rect,bool focused){
 if(!beamPacked||beamRectIndex<0||!texture||!rect.IsValid())return;
 if(atlasW<=0||atlasH<=0)return;
 const Pix p=Q(rect);if(!p.ok())return;
 const float u0=float(beamX)/atlasW,u1=float(beamX+BEAM_W)/atlasW;
 const float v0=float(beamY)/atlasH,v1=float(beamY+BEAM_H)/atlasH;
 d->AddImage(texture,ImVec2(static_cast<float>(p.l),static_cast<float>(p.t)),
  ImVec2(static_cast<float>(p.r),static_cast<float>(p.b)),ImVec2(u0,v0),ImVec2(u1,v1));
 if(focused)Box(p.l,p.t,p.r,p.b,IM_COL32(150,54,26,16));
}

// Page numbers use native raster sizes and offset shadows for legibility.
 void Number(std::wstring_view s,const IntRect& rect,ImFont* font,float px,ImU32 color,ImU32 shadowColor,int halo=76,int deep=190){
  if(s.empty()||!font||px<=0.f||!rect.IsValid())return;
  const auto a=P(static_cast<float>(rect.x),static_cast<float>(rect.y));
  const auto b=P(static_cast<float>(rect.x+rect.width),static_cast<float>(rect.y+rect.height));
  if(b.x-a.x<4.f||b.y-a.y<4.f)return;
 auto u=Utf8(s);auto size=font->CalcTextSizeA(px,FLT_MAX,0,u.c_str());
 const float avail=b.x-a.x;
 // Long page numbers may exceed narrow cells.
 // Try the next smaller face before scaling down or omitting the number.
 if(size.x>avail){
  if(font==numFontL){font=numFontM;px=21.f;size=font->CalcTextSizeA(px,FLT_MAX,0,u.c_str());}
  if(size.x>avail&&font==numFontM){font=numFont;px=18.f;size=font->CalcTextSizeA(px,FLT_MAX,0,u.c_str());}
  if(size.x>avail){px=std::max(15.f,px*avail/size.x);size=font->CalcTextSizeA(px,FLT_MAX,0,u.c_str());}
  if(size.x>avail)return;
 }
  const float x=std::round(a.x+(b.x-a.x-size.x)*0.5f);
  const float y=std::round(a.y+(b.y-a.y-size.y)*0.5f);
  d->PushClipRect({a.x,a.y},{b.x,b.y},true);
  // A faint 3x3 shadow halo gives the glyph edge contrast.
  for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx)
   if(dx||dy)d->AddText(font,px,{x+dx,y+dy},Alpha(shadowColor,halo),u.c_str());
  d->AddText(font,px,{x+1,y+2},Alpha(shadowColor,deep),u.c_str());
  d->AddText(font,px,{x,y},color,u.c_str());
  d->PopClipRect();
 }

// Notes use a small font, a thin shadow and an ellipsis when needed.
// Choose an appropriate native 12, 15 or 18 px size without upscaling.
ImFont* NoteFace(float target,float& px){
 ImFont* pick{};
 for(ImFont* f:{noteFont,noteFontM,noteFontL}){
  if(f&&f->FontSize+0.5f>=target){pick=f;break;}
 }
 if(!pick)pick=noteFontL?noteFontL:(noteFontM?noteFontM:noteFont);
 px=pick?pick->FontSize:target;
 return pick;
}
bool Caption(std::wstring_view s,const IntRect& rect,float targetPx,ImU32 color,ImU32 shadowColor,int shadowAlpha=190){
 if(s.empty()||targetPx<=0.f||!rect.IsValid())return false;
 float px=targetPx;ImFont* font{};
 // Use the configured note face; SimSun is selected only explicitly.
 // Avoid upscaling rasterized glyphs.
 if(!noteUseCrisp){
  for(ImFont* f:{noteFace,noteFallback})
   if(f&&HasGlyphs(s,f)){font=f;px=std::min(targetPx,f->FontSize);break;}
  if(!font&&labelFont&&HasGlyphs(s,labelFont)){font=labelFont;px=std::min(targetPx,labelFont->FontSize);}
 }
 if(!font){
  font=NoteFace(targetPx,px);
  if(font&&!HasGlyphs(s,font))for(ImFont* f:{noteFont,noteFontM,noteFontL,labelFont})
   if(f&&HasGlyphs(s,f)){font=f;px=std::min(targetPx,f->FontSize);break;}
 }
 if(!font)return false;
 const auto a=P(static_cast<float>(rect.x),static_cast<float>(rect.y));
 const auto b=P(static_cast<float>(rect.x+rect.width),static_cast<float>(rect.y+rect.height));
 const float width=b.x-a.x;
 if(width<6.f||b.y-a.y<4.f)return false;
 auto measure=[&](const std::wstring& t,float size){if(t.empty())return 0.f;auto u=Utf8(t);return font->CalcTextSizeA(size,FLT_MAX,0,u.c_str()).x;};
 // Reduce the note to fit; use an ellipsis only below the shrink threshold.
 const float floorPx=std::max(8.f,targetPx*0.72f);
 if(measure(std::wstring(s),px)>width)
  for(float step=1.f;px-step>=floorPx;step+=1.f)
   if(measure(std::wstring(s),px-step)<=width){px-=step;break;}
 std::wstring text(s);
 const bool truncated = measure(text,px)>width;
 if(truncated){
  while(!text.empty()&&measure(text+L"\x2026",px)>width){
   text.pop_back();
   if(!text.empty()&&text.back()>=0xD800&&text.back()<=0xDBFF)text.pop_back();
  }
  if(text.empty())return true;
  text+=L"\x2026";
 }
 auto u=Utf8(text);const auto size=font->CalcTextSizeA(px,FLT_MAX,0,u.c_str());
 const float x=std::round(a.x+(width-size.x)*0.5f);
 const float y=std::round(a.y+(b.y-a.y-size.y)*0.5f);
 d->PushClipRect({a.x,a.y},{b.x,b.y},true);
 if(shadowAlpha>0)d->AddText(font,px,{x+1,y+1},Alpha(shadowColor,shadowAlpha),u.c_str());
 d->AddText(font,px,{x,y},color,u.c_str());
 d->PopClipRect();
 return truncated;
}

// Numbers use three native font sizes and stay inside the cell.

// The darkred skin paints its own scrollbar.
// Classic leaves the existing track and thumb in plugin.cpp visible.
// The original thumb brightens on hover and while dragging.
// A duplicate overlay would cover that styling.
void Bar(const IntRect& track,const IntRect& thumb,const PlateLook& k){
 const Pix t=Q(track);if(!t.ok())return;
 // The translucent track dims the decoration beneath it.
 Box(t.l,t.t,t.r,t.b,IM_COL32(10,9,7,205));
 LineV(t.l,t.t,t.b,IM_COL32(4,3,2,170));
 LineV(t.r-1,t.t,t.b,IM_COL32(30,24,18,140));
 const Pix u=Q(thumb);if(!u.ok())return;
 const float x0=static_cast<float>(u.l),x1=static_cast<float>(u.r);
 const float y0=static_cast<float>(u.t),y1=static_cast<float>(u.b);
 if(x1-x0<2.f||y1-y0<2.f)return;
 const ImU32 coreTop=IM_COL32(80,31,22,255),coreBot=IM_COL32(58,22,17,255);
 const ImU32 fadeTop=IM_COL32(80,31,22,0),fadeBot=IM_COL32(58,22,17,0);
 const float a0=x0+(x1-x0)*0.24f,a1=x1-(x1-x0)*0.24f;
 d->AddRectFilledMultiColor({x0,y0},{a0,y1},fadeTop,coreTop,coreBot,fadeBot);
 d->AddRectFilledMultiColor({a0,y0},{a1,y1},coreTop,coreTop,coreBot,coreBot);
 d->AddRectFilledMultiColor({a1,y0},{x1,y1},coreTop,fadeTop,fadeBot,coreBot);
}

 float Width(std::wstring_view s,float px,ImFont* font){auto u=Utf8(s);return font->CalcTextSizeA(px,FLT_MAX,0,u.c_str()).x;}
 struct Run {ImFont* font{};float px{},left{},top{},right{},bottom{};};
 struct Bounds {float left{},right{},height{};float width()const{return right-left;}};
 Bounds Measure(std::wstring_view text,const Run& r){
  auto u=Utf8(text);auto size=r.font->CalcTextSizeA(r.px,FLT_MAX,0,u.c_str());Bounds b{0,size.x,size.y};float pen=0,factor=r.px/r.font->FontSize;
  for(wchar_t c:text){auto* g=r.font->FindGlyph(static_cast<ImWchar>(c));if(g){b.left=std::min(b.left,pen+g->X0*factor);b.right=std::max(b.right,pen+g->X1*factor);pen+=g->AdvanceX*factor;}}
  return b;
 }
 Run Layout(std::wstring_view text,IntRect rect,float maximum,bool fitShort,bool note=false,ImFont* fixedFace=nullptr){
  const float cap=std::floor(std::min(maximum,static_cast<float>(rect.height)));
  Run r{};
  r.font=fixedFace?fixedFace:PickFont(cap,text,note);
  auto a=P(float(rect.x),float(rect.y)),b=P(float(rect.x+rect.width),float(rect.y+rect.height));r.left=a.x;r.top=a.y;r.right=b.x;r.bottom=b.y;
  // Fixed faces have physical pixel sizes. All other callers retain layout scaling.
  const float height=r.bottom-r.top;
  if(fixedFace)
   r.px=std::max(1.f,std::min(r.font->FontSize,std::floor(height)));
  else
   r.px=std::max(1.f,std::min(std::round(std::min(cap,r.font->FontSize)*std::min(sx,sy)),height));
  const float minimum=std::min(9.f,r.px);
  while(fitShort&&text.size()<=3&&r.px>minimum&&Measure(text,r).width()>r.right-r.left)--r.px;
  return r;
 }
 void Text(std::wstring s,IntRect rect,float maximum,bool center=true,bool note=false){
  if(s.empty()||!rect.IsValid())return;auto r=Layout(s,rect,maximum,true,note);auto text=s;
  while(!s.empty()&&Measure(text,r).width()>r.right-r.left){s.pop_back();if(!s.empty()&&s.back()>=0xD800&&s.back()<=0xDBFF)s.pop_back();text=s+L"…";}
  if(Measure(text,r).width()>r.right-r.left)return;auto b=Measure(text,r);
  float x=std::round(r.left+(center?std::max(0.f,(r.right-r.left-b.width())/2):0.f)-b.left),y=std::round(r.top+std::max(0.f,(r.bottom-r.top-b.height)/2));
  auto u=Utf8(text);d->PushClipRect({r.left,r.top},{r.right,r.bottom},true);if(shadow)d->AddText(r.font,r.px,{x+1,y+1},shadow,u.c_str());d->AddText(r.font,r.px,{x,y},ink,u.c_str());d->PopClipRect();
 }
 // Result text keeps the whole string and shrinks to the available cell.
 Run SearchRun(std::wstring_view text, IntRect rect, float maximum, ImFont* face=nullptr) {
  auto run = Layout(text, rect, maximum, false, true);
  if (face || (searchLabelFont && HasGlyphs(text, searchLabelFont))) {
   run.font = face ? face : searchLabelFont;
   const float cap = std::floor(std::min(maximum, static_cast<float>(rect.height)));
   run.px = std::max(1.f, std::min(std::round(std::min(cap, run.font->FontSize)*std::min(sx,sy)),
                                  run.bottom - run.top));
  }
  return run;
 }
 void SearchText(std::wstring_view text,IntRect rect,float maximum,bool centered,IntRect socketRing={},ImFont* opticalFace=nullptr){
  if(text.empty()||!rect.IsValid())return;
  auto run=SearchRun(text,rect,maximum,opticalFace);if(!run.font)return;
  auto bounds=Measure(text,run);
  const float available=run.right-run.left;
  if(available<=0.f)return;
  if(bounds.width()>available&&bounds.width()>0.f){
   run.px=std::max(1.f,run.px*available/bounds.width());bounds=Measure(text,run);
  }
  float x=run.left-bounds.left+(centered?std::max(0.f,(available-bounds.width())*.5f):0.f);
  float y=run.top+std::max(0.f,(run.bottom-run.top-bounds.height)*.5f);
  if(opticalFace){
   float left=FLT_MAX,right=-FLT_MAX,top=FLT_MAX,bottom=-FLT_MAX,pen=0.f;
   for(const wchar_t ch:text){
    const auto* glyph=run.font->FindGlyphNoFallback(static_cast<ImWchar>(ch));
    if(!glyph)continue;
    if(glyph->Visible){
     left=std::min(left,pen+glyph->X0);right=std::max(right,pen+glyph->X1);
     top=std::min(top,glyph->Y0);bottom=std::max(bottom,glyph->Y1);
    }
    pen+=glyph->AdvanceX;
   }
   const float factor=run.px/run.font->FontSize;
   if(centered&&left<right)x=(run.left+run.right-(left+right)*factor)*.5f;
   if(top<bottom)y=(run.top+run.bottom-(top+bottom)*factor)*.5f;
   x=std::round(x);
   y=std::round(y);
  }
  if (socketRing.IsValid()) {
   const auto a = P(static_cast<float>(socketRing.x), static_cast<float>(socketRing.y));
   const auto b = P(static_cast<float>(socketRing.x + socketRing.width),
                    static_cast<float>(socketRing.y + socketRing.height));
   const auto* digit = run.font->FindGlyph(static_cast<ImWchar>(text.front()));
   const float scale = run.px / run.font->FontSize;
   const float centerY = digit ? y + (digit->Y0 + digit->Y1) * scale * .5f : (a.y + b.y) * .5f;
   const float cap = std::min(b.x - a.x, b.y - a.y);
   const float diameter = digit ? std::min(cap, (digit->Y1 - digit->Y0) * scale * 1.23f) : cap;
   const float stroke = std::max(1.f, diameter * .13f);
   d->AddCircle({(a.x + b.x) * .5f, centerY}, std::max(.5f, (diameter - stroke) * .5f), ink, 0, stroke);
  }
  const auto utf8=Utf8(text);
  d->PushClipRect({run.left,run.top},{run.right,run.bottom},true);
  d->AddText(run.font,run.px,{x,y},ink,utf8.c_str());
  d->PopClipRect();
 }
 void SearchIcon(wchar_t ch, IntRect rect) {
  if (!searchIconFont || !rect.IsValid()) return;
  const auto* glyph = searchIconFont->FindGlyphNoFallback(static_cast<ImWchar>(ch));
  if (!glyph || !glyph->Visible) return;
  const float width = glyph->X1 - glyph->X0, height = glyph->Y1 - glyph->Y0;
  if (width <= 0.f || height <= 0.f) return;
  const auto topLeft = P(static_cast<float>(rect.x), static_cast<float>(rect.y));
  const auto bottomRight = P(static_cast<float>(rect.x + rect.width), static_cast<float>(rect.y + rect.height));
  const float fit = std::min((bottomRight.x - topLeft.x) * .86f / width,
                             (bottomRight.y - topLeft.y) * .67f / height);
  if (fit <= 0.f) return;
  const float x = std::round((topLeft.x + bottomRight.x - width * fit) * .5f);
  const float y = std::round((topLeft.y + bottomRight.y - height * fit) * .5f);
  d->AddImage(texture, {x, y}, {x + width * fit, y + height * fit},
              {glyph->U0, glyph->V0}, {glyph->U1, glyph->V1}, ink);
 }
 ImFont* ChineseSearchFace(IntRect rect) const noexcept {
  const float outputHeight=std::floor(rect.height*sy);
  return chineseSearchFont&&outputHeight>=kChineseSearchPx?chineseSearchFont:labelFont;
 }
 void Edit(const Input& input,IntRect rect,float maximum,bool center=false,bool note=false,ImFont* fixedFace=nullptr){
  std::wstring text=input.text;size_t caret=std::min<size_t>(input.end,text.size()),a=std::min<size_t>(input.start,text.size()),b=caret;size_t compBegin=0,compLength=0;
  bool selected=input.focused&&a!=b;
  if(input.focused&&input.composing&&!input.composition.empty()){auto begin=std::min<size_t>(input.compStart,text.size()),end=std::clamp<size_t>(input.compEnd,begin,text.size());text=input.text.substr(0,begin)+input.composition+input.text.substr(end);compBegin=begin;compLength=input.composition.size();caret=begin+std::min<size_t>(input.compCursor,compLength);selected=false;}
  else if(text.empty()&&(!input.focused||!input.placeholderCleared)){text=input.placeholder;caret=0;selected=input.focused&&input.placeholderSelected;a=0;b=selected?text.size():0;}
  auto r=Layout(text,rect,maximum,center,note,fixedFace);auto bounds=Measure(text,r);float caretX=Width(text.substr(0,caret),r.px,r.font);
  const bool fits=bounds.width()<=r.right-r.left;
  // Only overflowing text scrolls; reserve the caret inside the viewport, never steal the first glyph's pixels.
  float offset=(!fits&&input.focused)?std::max(0.f,caretX-(r.right-r.left)+2):0.f;
  float x=std::round(r.left+((center&&fits)?std::max(0.f,(r.right-r.left-bounds.width())/2):0.f)-bounds.left-offset);
  float y=std::round(r.top+std::max(0.f,(r.bottom-r.top-bounds.height)/2));
  if(fixedFace){
   float top=FLT_MAX,bottom=-FLT_MAX;
   for(const auto ch:text){
    const auto* glyph=r.font->FindGlyphNoFallback(static_cast<ImWchar>(ch));
    if(glyph&&glyph->Visible){top=std::min(top,glyph->Y0);bottom=std::max(bottom,glyph->Y1);}
   }
   if(top<bottom)y=std::round((r.top+r.bottom-(top+bottom)*r.px/r.font->FontSize)*.5f);
  }
  d->PushClipRect({r.left,r.top},{r.right,r.bottom},true);
  if(selected){auto lo=std::min(a,b),hi=std::max(a,b);d->AddRectFilled({x+Width(text.substr(0,lo),r.px,r.font),y},{x+Width(text.substr(0,hi),r.px,r.font),y+r.px},IM_COL32(126,105,57,185));}
  auto u=Utf8(text);if(shadow)d->AddText(r.font,r.px,{x+1,y+1},shadow,u.c_str());d->AddText(r.font,r.px,{x,y},ink,u.c_str());
  if(compLength){float x1=x+Width(text.substr(0,compBegin),r.px,r.font),x2=x+Width(text.substr(0,compBegin+compLength),r.px,r.font);d->AddLine({x1,y+r.px-1},{x2,y+r.px-1},IM_COL32(222,208,166,255));}
  if(input.focused&&input.blink&&!selected){float cx=std::clamp(x+caretX,r.left,r.right-1);d->AddLine({cx,y+1},{cx,y+r.px-1},IM_COL32(244,230,191,255));}d->PopClipRect();
 }
};

bool Overlaps(ImVec4 a, ImVec4 b) noexcept {
 return a.x<b.z && b.x<a.z && a.y<b.w && b.y<a.w;
}

// Partition the screen into non-overlapping scissors. Each native background
// (including a separately positioned footer or comparison tooltip) cuts only
// its own rectangle out of our later GPU layer. Input geometry is unchanged.
template<class Draw>
void DrawOutsideTooltips(ImVec4 area, const ImVec4* mask, size_t count, const Draw& draw) {
 if(area.x>=area.z||area.y>=area.w)return;
 for(size_t i=0;i<count;++i){
  if(!Overlaps(area,mask[i]))continue;
  const ImVec4 cut{std::max(area.x,mask[i].x),std::max(area.y,mask[i].y),
                   std::min(area.z,mask[i].z),std::min(area.w,mask[i].w)};
  mask+=i+1;count-=i+1;
  DrawOutsideTooltips({area.x,area.y,area.z,cut.y},mask,count,draw);
  DrawOutsideTooltips({area.x,cut.w,area.z,area.w},mask,count,draw);
  DrawOutsideTooltips({area.x,cut.y,cut.x,cut.w},mask,count,draw);
  DrawOutsideTooltips({cut.z,cut.y,area.z,cut.w},mask,count,draw);
  return;
 }
 draw(area);
}

void Render(const FrameContextV2* f,void*) noexcept {try{
 std::shared_ptr<const Frame> snapshot;NativeTooltips tooltips;
 {
  std::lock_guard<std::mutex> lock(packetMutex);
  snapshot=std::move(packet);tooltips=pendingTooltips;pendingTooltips.count=0;
  frameVisible=snapshot&&snapshot->layout.valid&&GetTickCount64()-snapshot->tick<=301;
 }
 if(!ready||stopping||!f||!f->imguiContext||!frameVisible.load(std::memory_order_acquire)||!snapshot)return;
 ImGui::SetCurrentContext(static_cast<ImGuiContext*>(f->imguiContext));
 if(!ValidAtlas()){ready=false;retry=true;return;}
 const auto& s=*snapshot;auto* atlas=ImGui::GetIO().Fonts;if(!atlas->TexID||!labelFont)return;
 const auto display=ImGui::GetIO().DisplaySize;
 Painter p{ImGui::GetForegroundDrawList(),atlas->TexID,1,1};if(s.clientWidth>0&&s.clientHeight>0){p.sx=display.x/s.clientWidth;p.sy=display.y/s.clientHeight;}
 const bool darkSkin=s.skin!=static_cast<int>(GridSkin::Classic);
 const bool ultraSkin=s.skin==static_cast<int>(GridSkin::DarkRedUltra)&&ultraPacked;
 const ImU32 inkIdle=darkSkin?IM_COL32(217,190,133,255):IM_COL32(238,231,210,255);
 const ImU32 inkActive=darkSkin?IM_COL32(251,221,143,255):IM_COL32(238,231,210,255);
 p.ink=inkIdle;
 const ImU32 chevronInk=darkSkin?IM_COL32(196,170,116,255):IM_COL32(208,191,136,255);
 // Palette used by the procedural iron renderer.
 PlateLook look{};
 look.dark=darkSkin;
 look.outer=IM_COL32(3,3,3,255);
 if(darkSkin){
  look.rim=IM_COL32(34,29,24,255);      look.rimTop=IM_COL32(56,48,38,255);
  look.ledge=IM_COL32(18,15,13,255);    look.seam=IM_COL32(7,6,6,255);
  look.edgeIn=IM_COL32(20,16,13,255);
  look.faceA=IM_COL32(13,11,9,255);     look.faceB=IM_COL32(24,20,16,255);   look.faceC=IM_COL32(28,23,18,255);
  look.footShade=IM_COL32(13,10,9,255); look.footRim=IM_COL32(38,32,25,255);
  look.blood=IM_COL32(112,22,11,255);   look.bloodDim=IM_COL32(80,15,8,255); look.bloodWash=IM_COL32(88,16,9,255);
  look.hoverWash=IM_COL32(150,120,80,255);
  look.ink=IM_COL32(238,210,152,255);   look.inkSel=IM_COL32(255,228,152,255);
  look.note=IM_COL32(222,201,162,255);  look.inkShadow=IM_COL32(0,0,0,255);
  look.selA=IM_COL32(34,5,4,255);       look.selB=IM_COL32(78,24,13,255);
  look.selEdge=IM_COL32(12,4,3,255);
  look.gold=IM_COL32(152,118,66,255);   look.goldLit=IM_COL32(184,146,84,255);
  look.floor=IM_COL32(86,66,48,96);
  look.slotBody=IM_COL32(14,13,11,255); look.slotLip=IM_COL32(66,60,50,170);
  look.slotInner=IM_COL32(7,6,5,255);   look.slotFace=IM_COL32(13,11,9,255);
  look.rivet=IM_COL32(80,74,62,255);    look.rivetLit=IM_COL32(126,116,98,255);
  look.focusWash=IM_COL32(96,22,10,24); look.focusEdge=IM_COL32(138,104,58,235);
 }else{
  look.rim=IM_COL32(104,94,78,255);     look.rimTop=IM_COL32(126,114,94,255);
  look.ledge=IM_COL32(56,50,42,255);    look.seam=IM_COL32(26,22,19,255);
  look.edgeIn=IM_COL32(64,56,47,255);
  look.faceA=IM_COL32(86,77,65,255);    look.faceB=IM_COL32(70,63,53,255);   look.faceC=IM_COL32(60,54,45,255);
  look.footShade=IM_COL32(30,26,21,255);look.footRim=IM_COL32(116,102,84,255);
  look.recessed=false;
  look.blood=IM_COL32(140,52,26,255);   look.bloodDim=IM_COL32(110,40,20,255);look.bloodWash=IM_COL32(130,46,24,255);
  look.hoverWash=IM_COL32(196,176,142,255);
  look.ink=IM_COL32(238,231,210,255);   look.inkSel=IM_COL32(238,231,210,255);
  look.note=IM_COL32(238,231,210,255);  look.inkShadow=IM_COL32(0,0,0,255);
  look.selA=IM_COL32(104,82,42,255);    look.selB=IM_COL32(162,132,70,255);
  look.selEdge=IM_COL32(34,24,12,255);
  look.gold=IM_COL32(142,114,70,255);   look.goldLit=IM_COL32(170,140,90,255);
  look.floor=IM_COL32(104,88,68,104);
  look.slotBody=IM_COL32(34,29,24,255); look.slotLip=IM_COL32(122,106,86,190);
  look.slotInner=IM_COL32(14,11,9,255); look.slotFace=IM_COL32(28,24,20,255);
  look.rivet=IM_COL32(110,96,76,255);   look.rivetLit=IM_COL32(158,140,112,255);
  look.focusWash=IM_COL32(150,124,60,26);look.focusEdge=IM_COL32(178,150,96,235);
 }
 auto screenRect=[&](IntRect r){
  const auto a=p.P(float(r.x),float(r.y)),b=p.P(float(r.x+r.width),float(r.y+r.height));
  return ImVec4{a.x,a.y,b.x,b.y};
 };
 const ImVec4 viewport{0,0,display.x,display.y};
 // The native bank panel draws its search results before this overlay.
 // A page tile painted over those results would cut through the labels.
 // Clip out tiles and scrollbars where the search dropdown overlaps.
 // Leave the search results unobstructed while the dropdown is open.
 const bool dropdownShown=s.layout.dropdownBox.IsValid()&&s.layout.visibleRowCount>0;
 const ImVec4 dropdownScreen=dropdownShown?screenRect(s.layout.dropdownBox):ImVec4{0,0,0,0};
 const auto clearOfDropdown=[&](IntRect r){return !dropdownShown||!Overlaps(screenRect(r),dropdownScreen);};
 std::array<ImVec4,12> masks{};size_t count=0;
 for(size_t i=0;i<tooltips.count;++i){
  const auto rect=screenRect(tooltips.rects[i]);
  if(!Overlaps(rect,viewport))continue;
  if(!Overlaps(rect,screenRect(s.layout.searchBox)) &&
     !Overlaps(rect,screenRect(s.layout.pageButtonRect)) &&
     !std::any_of(s.cells.begin(),s.cells.end(),[&](const Cell& cell){return Overlaps(rect,screenRect(cell.rect));}) &&
     !std::any_of(s.cells.begin(),s.cells.end(),[](const Cell& cell){return cell.hovered&&!cell.editing&&!cell.name.empty();}))continue;
  masks[count++]=rect;
 }
 std::wstring hoverTip;IntRect tipAnchor{};float tipFontSize=18.f;
 const auto scaleAlpha=[&](int firstVertex,unsigned opacity){
  if(opacity==100)return;
  for(int i=firstVertex;i<p.d->VtxBuffer.Size;++i){
   auto& color=p.d->VtxBuffer[i].col;
   const ImU32 alpha=((color>>IM_COL32_A_SHIFT)&255u)*opacity/100u;
   color=(color&~IM_COL32_A_MASK)|(alpha<<IM_COL32_A_SHIFT);
  }
 };
 const auto isHit=[&](const Cell& cell){return cell.hovered&&clearOfDropdown(cell.rect);};
 const auto hit=std::find_if(s.cells.begin(),s.cells.end(),isHit);
 enum class PaintPart { All, UnderItem, AboveItem };
 const auto paint = [&](ImVec4 clip,unsigned plateOpacity,unsigned textOpacity, PaintPart part=PaintPart::All){
  p.d->PushClipRect({clip.x,clip.y},{clip.z,clip.w},true);
  const auto overlaps=[&](IntRect r){return Overlaps(screenRect(r),clip);};
 // Choose the closest native number size based on the displayed cell height.
 const float cellH = s.cells.empty()?44.f:static_cast<float>(s.cells.front().rect.height)*p.sy;
 // A configured note pixel size takes priority over the UI-scaled default.
 // Caption fitting shrinks long notes inside their available width.
 const float notePx = noteOptions.pixelSize>0
  ? static_cast<float>(noteOptions.pixelSize)
  : std::clamp(std::round(s.layout.scale*32.f),11.f,21.f);
 // Reserve the lower half for a note when one is present.
 auto numRun=[&](bool named,ImFont*& font)->float{
  const float target=cellH*(named?0.40f:0.46f);
  const float sizes[3]={18.f,21.f,24.f};ImFont* fonts[3]={numFont,numFontM,numFontL};
  int best=0;float gap=1e9f;
  for(int i=0;i<3;++i){const float d=std::fabs(sizes[i]-target);if(d<gap){gap=d;best=i;}}
  font=fonts[best];return sizes[best];
 };
 for(const auto& c:s.cells){
  if(!overlaps(c.rect)||!clearOfDropdown(c.rect))continue;
  if(part==PaintPart::AboveItem&&(!s.holdingItem||hit==s.cells.end()||&c!=&*hit))continue;
  const bool onNow=c.active||c.editing;
  if(part!=PaintPart::AboveItem){
  unsigned seed=2166136261u;for(wchar_t ch:c.number)seed=(seed^(static_cast<unsigned>(ch)))*16777619u;seed^=static_cast<unsigned>(c.rect.y*31+c.rect.x);
  const int plateStart=p.d->VtxBuffer.Size;
  if(ultraSkin)p.UltraPlate(c.rect,onNow,seed);
  else p.Plate(c.rect,look,onNow?2:(c.hovered&&!s.holdingItem?1:0),seed);
  if(c.match){
   const auto mq=p.Q(c.rect);
   if(darkSkin){
    // Draw the darkred match outline as an inset gold gradient on all four edges.
    // Inset successive one-pixel bands to form mitred corners.
    // Snap bands to pixels; classic retains its single solid gold outline.
    const float stops[5][5]={ // u, r, g, b, a(0..1)
     {0.00f, 78.f, 62.f, 30.f, 0.20f},
     {0.40f,150.f,122.f,60.f, 0.46f},
     {0.55f,186.f,156.f,88.f, 0.58f},
     {0.75f,142.f,112.f,52.f, 0.32f},
     {1.00f, 60.f, 44.f,18.f, 0.00f},
    };
    constexpr int kBand=5;
    for(int i=0;i<kBand;++i){
     const float u=float(i)/float(kBand-1);
     int k=0;while(k<3&&u>stops[k+1][0])++k;
     const float* a=stops[k];const float* b=stops[k+1];
     const float t=(b[0]==a[0])?0.f:(u-a[0])/(b[0]-a[0]);
     auto ch=[&](int j){return int(std::lround(a[j]+(b[j]-a[j])*t));};
     const int alpha=int(std::lround((a[4]+(b[4]-a[4])*t)*255.f));
     if(alpha<=0)continue;
     const ImU32 col=IM_COL32(ch(1),ch(2),ch(3),alpha);
     const int l=mq.l+i,tp=mq.t+i,r=mq.r-1-i,bt=mq.b-1-i;
     if(r<=l||bt<=tp)break;
     p.Box(l,tp,r+1,tp+1,col);
     p.Box(l,bt,r+1,bt+1,col);
     p.Box(l,tp+1,l+1,bt,col);
     p.Box(r,tp+1,r+1,bt,col);
    }
   }
   // Classic match: one inset solid gold outline.
   else p.d->AddRect(p.P(float(c.rect.x+1),float(c.rect.y+1)),
    p.P(float(c.rect.x+c.rect.width-1),float(c.rect.y+c.rect.height-1)),IM_COL32(228,193,95,255));
  }
  if(ultraSkin&&c.hovered&&!s.holdingItem){
   const auto q=p.Q(c.rect);
   if(q.w()>4&&q.h()>4)p.d->AddRect({q.l+1.5f,q.t+1.5f},{q.r-1.5f,q.b-1.5f},IM_COL32(193,216,235,240));
  }
  scaleAlpha(plateStart,plateOpacity);
  }
  const int textStart=p.d->VtxBuffer.Size;
  const bool named=!c.name.empty()||c.editing;
  const int pad=4,half=(c.rect.height-pad*2)/2;
  IntRect number{c.rect.x+pad,c.rect.y+pad+1,c.rect.width-pad*2,named?half:c.rect.height-pad*2-1};
  ImFont* nf=numFont;const float numPx=numRun(named,nf);
  // A softer wine-red shadow keeps selected red tiles readable.
  const ImU32 inkShadow=onNow?IM_COL32(36,6,4,255):look.inkShadow;
  // Classic selected tiles retain the original text color.
  // Classic has no extra text shadow.
  // This keeps the warm highlight from gaining a heavy dark outline.
  // An explicit page color overrides the skin color, including when selected.
  const ImU32 tabInk=c.color?IM_COL32((c.color>>16)&0xFFu,(c.color>>8)&0xFFu,c.color&0xFFu,255):0;
  const ImU32 numInk=tabInk?tabInk:((onNow&&darkSkin)?look.inkSel:look.ink);
  const int haloA=darkSkin?(onNow?52:76):0, deepA=darkSkin?(onNow?150:190):0;
  p.Number(c.number,number,nf,numPx,numInk,inkShadow,haloA,deepA);
  if(named){
   IntRect name{c.rect.x+pad,c.rect.y+pad+half,c.rect.width-pad*2,c.rect.height-pad*2-half};
   const ImU32 capInk=tabInk?tabInk:((onNow&&darkSkin)?IM_COL32(234,184,118,255):look.note);
   if(c.editing){const float captionUnits=noteOptions.pixelSize>0?static_cast<float>(noteOptions.pixelSize):std::min(21.f,s.layout.scale*32);p.ink=capInk;p.shadow=look.inkShadow;p.Edit(c.edit,name,captionUnits,true,true);p.shadow=0;p.ink=look.ink;}
   else if(p.Caption(c.name,name,notePx,capInk,inkShadow,darkSkin?190:0)&&c.hovered&&!s.holdingItem){
    hoverTip=c.number+L" "+c.name;
    tipAnchor=c.rect;
    tipFontSize=notePx;
   }
  }
  scaleAlpha(textStart,textOpacity);
 }
 if(part!=PaintPart::AboveItem){
 // Draw a custom vertical scrollbar for darkred only.
if(darkSkin){
 if(s.layout.pagePickerHasScrollbar&&s.layout.pagePickerScrollbarTrack.IsValid()&&overlaps(s.layout.pagePickerScrollbarTrack)&&clearOfDropdown(s.layout.pagePickerScrollbarTrack))
  p.Bar(s.layout.pagePickerScrollbarTrack,s.layout.pagePickerScrollbarThumb,look);
 if(s.layout.pagePickerRightHasScrollbar&&s.layout.pagePickerRightScrollbarTrack.IsValid()&&overlaps(s.layout.pagePickerRightScrollbarTrack)&&clearOfDropdown(s.layout.pagePickerRightScrollbarTrack))
  p.Bar(s.layout.pagePickerRightScrollbarTrack,s.layout.pagePickerRightScrollbarThumb,look);
}

 if(s.layout.searchBox.IsValid()&&(overlaps(s.layout.searchBox)||overlaps(s.layout.pageButtonRect))){
 const bool nativeSearch=!HasGlyphs(s.search.text)||!HasGlyphs(s.search.composition)||!HasGlyphs(s.search.placeholder);
 // Classic search and expander use the original nine-slice material.
 if(!darkSkin&&matPacked){
  p.MatTile(s.layout.searchBox,nativeSearch);
  p.MatTile(s.layout.pageButtonRect,false);
  if(s.buttonHovered)p.Fill(IntRect{s.layout.pageButtonRect.x+4,s.layout.pageButtonRect.y+4,s.layout.pageButtonRect.width-8,s.layout.pageButtonRect.height-8},IM_COL32(195,188,162,25));
 }else{
  // Darkred uses the beam strip and falls back to a procedural slot.
  if(beamPacked)p.Beam(s.layout.searchBox,false);
  else{p.Slot(s.layout.searchBox,look,false,true);p.Slot(s.layout.pageButtonRect,look,false,false);}
  if(s.buttonHovered){const auto bq=p.Q(s.layout.pageButtonRect);p.Box(bq.l+1,bq.t+1,bq.r-1,bq.b-1,look.focusWash);}
 }
 auto b=s.layout.pageButtonRect;float cx=b.x+b.width*.5f,cy=b.y+b.height*.5f,hw=std::max(3.f,s.layout.scale*7);bool up=s.layout.pagePickerOpen;p.d->AddTriangleFilled(p.P(cx-hw,cy+(up?hw/2:-hw/2)),p.P(cx+hw,cy+(up?hw/2:-hw/2)),p.P(cx,cy+(up?-hw/2:hw/2)),chevronInk);
 if(!nativeSearch){
  const bool chinese=StashUi::IsChinese(StashUi::CurrentLanguage());
  auto r=s.layout.searchTextRect;
  const int pad=chinese?3:5;
  r.y+=pad;r.height-=2*pad;
  p.ink=(s.search.text.empty()&&!s.search.focused)?
     (darkSkin?IM_COL32(146,128,99,255):IM_COL32(198,186,163,255)):inkIdle;
  p.shadow=look.inkShadow;
  p.Edit(s.search,r,std::min(27.f,s.layout.scale*42),
         false,false,chinese?p.ChineseSearchFace(r):nullptr);
  p.shadow=0;p.ink=inkIdle;
 }
 }
 }
 if(part!=PaintPart::UnderItem){
 // Draw the page color palette above the tiles and below tooltips.
if(s.colorPicker.visible&&s.colorPicker.geometry.panel.IsValid()){
 const auto& cp=s.colorPicker;
 const auto& panel=cp.geometry.panel;
 const float su=std::max(1.f,std::min(p.sx,p.sy));
 const auto rad=[&](float v){return std::max(1.f,std::round(v*su));};
 p.d->AddRectFilled(p.P(float(panel.x),float(panel.y)),p.P(float(panel.x+panel.width),float(panel.y+panel.height)),IM_COL32(16,13,10,247),rad(5));
 p.d->AddRect(p.P(float(panel.x),float(panel.y)),p.P(float(panel.x+panel.width),float(panel.y+panel.height)),darkSkin?IM_COL32(150,44,36,255):IM_COL32(168,138,72,255),rad(5),0,std::max(1.f,std::round(s.layout.scale)));
 for(int i=0;i<=kTabColorDefaultIndex;++i){
  const auto rect=cp.geometry.Bounds(i);
  const int x=rect.x,y=rect.y,right=x+rect.width,bottom=y+rect.height;
  const uint32_t rgb=i==kTabColorDefaultIndex?0:kTabColorPalette[i];
  const ImU32 fill=rgb?IM_COL32((rgb>>16)&0xFFu,(rgb>>8)&0xFFu,rgb&0xFFu,255):IM_COL32(238,231,210,255);
  p.d->AddRectFilled(p.P(float(x),float(y)),p.P(float(right),float(bottom)),fill,rad(4));
  if(i==kTabColorDefaultIndex){
   const ImU32 previous=p.ink;
   p.ink=IM_COL32(52,44,33,255);
   const auto language=StashUi::CurrentLanguage();
   const auto label=StashUi::Text(language).defaultColor;
   ImFont* face=StashUi::IsChinese(language)&&chinesePaletteFont&&HasGlyphs(label,chinesePaletteFont)?chinesePaletteFont:nullptr;
   bool painted=false;
   const int lang=language==StashUi::Language::SimplifiedChinese?0:
                  language==StashUi::Language::TraditionalChinese?1:
                  language==StashUi::Language::Korean?2:-1;
   if(lang>=0&&paletteRectIndex>=0){
    auto* atlas=ImGui::GetIO().Fonts;
    const auto* sheet=atlas->GetCustomRectByIndex(paletteRectIndex);
    const auto a=p.P(static_cast<float>(rect.x),static_cast<float>(rect.y));
    const auto b=p.P(static_cast<float>(rect.x+rect.width),static_cast<float>(rect.y+rect.height));
    const auto* ink=PickPaletteInk(paletteInk,lang,static_cast<int>(std::floor(b.x-a.x)),
                                 static_cast<int>(std::floor(b.y-a.y)));
    if(sheet&&sheet->IsPacked()&&ink){
     const float x=std::round((a.x+b.x-ink->width)*.5f),y=std::round((a.y+b.y-ink->height)*.5f);
     const float u=static_cast<float>(sheet->X+ink->x),v=static_cast<float>(sheet->Y+ink->y);
     p.d->AddImage(atlas->TexID,{x,y},{x+ink->width,y+ink->height},
        {u/atlas->TexWidth,v/atlas->TexHeight},
        {(u+ink->width)/atlas->TexWidth,(v+ink->height)/atlas->TexHeight},p.ink);
     painted=true;
    }
   }
   if(!painted)p.SearchText(label,rect,face?kChinesePaletteFontSize:15.f,true,{},face);
   p.ink=previous;
  }
  if(rgb==cp.current)p.d->AddRect(p.P(float(x-2),float(y-2)),p.P(float(right+2),float(bottom+2)),IM_COL32(255,255,255,255),rad(6),0,std::max(2.f,std::round(2.f*su)));
  else if(cp.hoverIndex==static_cast<int>(i))p.d->AddRect(p.P(float(x-1),float(y-1)),p.P(float(right+1),float(bottom+1)),IM_COL32(240,214,140,255),rad(5),0,std::max(1.f,std::round(1.5f*su)));
 }
}
// This is last in our foreground draw list: the tooltip cannot be hidden by grid material.
 if(!hoverTip.empty()){
  const auto size=ImGui::GetIO().DisplaySize;auto* font=PickFont(tipFontSize,hoverTip,true);auto text=Utf8(hoverTip);
  const float px=std::max(12.f,std::min(21.f,tipFontSize)),padding=7.f;
  const float wrap=std::max(20.f,std::min(650.f,size.x-2*padding-8.f));
  const auto measured=font->CalcTextSizeA(px,FLT_MAX,wrap,text.c_str());
  const float w=std::min(size.x-4.f,measured.x+2*padding),h=std::min(size.y-4.f,measured.y+2*padding);
  const auto anchor=p.P(float(tipAnchor.x+tipAnchor.width),float(tipAnchor.y));
  float x=anchor.x+6.f;if(x+w>size.x-2.f)x=p.P(float(tipAnchor.x),0.f).x-w-6.f;
  x=std::clamp(x,2.f,std::max(2.f,size.x-w-2.f));float y=std::clamp(anchor.y,2.f,std::max(2.f,size.y-h-2.f));
  p.d->AddRectFilled({x,y},{x+w,y+h},IM_COL32(12,10,8,255));p.d->AddRect({x,y},{x+w,y+h},IM_COL32(170,140,72,255));
  p.d->AddText(font,px,{x+padding,y+padding},IM_COL32(231,205,126,255),text.c_str(),nullptr,wrap);
 }

 }
  p.d->PopClipRect();
 };
 const auto intersection=[](ImVec4 a,ImVec4 b){
  return ImVec4{std::max(a.x,b.x),std::max(a.y,b.y),std::min(a.z,b.z),std::min(a.w,b.w)};
 };
 std::array<ImVec4,2> reveal{};
 size_t revealCount=0;
 const auto item=screenRect(s.cursorItemArea);
 if(s.holdingItem&&s.cursorItemArea.IsValid()){
  for(const auto rail:{s.layout.pagePickerBox,s.layout.pagePickerRightBox}){
   if(!rail.IsValid())continue;
   const auto box=screenRect(rail);
   if(Overlaps(box,item))reveal[revealCount++]=intersection(box,item);
  }
 }
 const auto overlapsItem=[&](IntRect rect){return rect.IsValid()&&Overlaps(screenRect(rect),item);};
 const bool overlapsControl=s.cursorItemArea.IsValid()&&(
  overlapsItem(s.layout.searchBox)||overlapsItem(s.layout.pageButtonRect)||
  (darkSkin&&((s.layout.pagePickerHasScrollbar&&overlapsItem(s.layout.pagePickerScrollbarTrack))||
              (s.layout.pagePickerRightHasScrollbar&&overlapsItem(s.layout.pagePickerRightScrollbarTrack)))));
 // Shrink around the pointer, before clipping against either rail.
 const auto inset=[&](float fraction){
  const float x=(item.z-item.x)*fraction,y=(item.w-item.y)*fraction;
  return ImVec4{item.x+x,item.y+y,item.z-x,item.w-y};
 };
 const auto middle=inset(.065f),core=inset(.15f);
 const auto heldBorder=[&](ImVec4 clip){
  if(s.holdingItem&&hit!=s.cells.end()&&Overlaps(screenRect(hit->rect),clip)){
   const auto q=p.Q(hit->rect);
   if(q.r-q.l<10||q.b-q.t<10)return;
   p.d->PushClipRect({clip.x,clip.y},{clip.z,clip.w},true);
    p.d->AddRect({q.l+3.5f,q.t+3.5f},{q.r-3.5f,q.b-3.5f},IM_COL32(146,166,196,72),2.f);
    p.d->AddRect({q.l+1.5f,q.t+1.5f},{q.r-1.5f,q.b-1.5f},IM_COL32(201,212,232,240),2.f);
   p.d->PopClipRect();
  }
 };
 // The host builds the next early packet here. Its late pass is skipped only
 // after the game submitted a matching early draw.
 const bool drawnEarly=StashEarly::Consume(display.x,display.y);
 static bool loggedLayeredFrame=false;
 if(drawnEarly&&!loggedLayeredFrame){
  Info("Stash texture 0.4.28: native item drew after stash grid and controls.");
  loggedLayeredFrame=true;
 }
 if(s.holdingItem&&(revealCount||overlapsControl)&&StashEarly::Available()){
  static const char* lastStatus=nullptr;
  const auto* status=StashEarly::Status();
  if(status&&status!=lastStatus){Info(status);lastStatus=status;}
  auto* late=p.d;
  try{
   ImDrawList early(ImGui::GetDrawListSharedData());
   early._ResetForNewFrame();
   early.PushTextureID(atlas->TexID);
   early.PushClipRect({viewport.x,viewport.y},{viewport.z,viewport.w});
   p.d=&early;
   DrawOutsideTooltips(viewport,masks.data(),count,[&](ImVec4 clip){paint(clip,100,100,PaintPart::UnderItem);});
   StashEarly::Publish(early,*atlas,display.x,display.y);
  }catch(...){}
  p.d=late;
 }
 DrawOutsideTooltips(viewport,masks.data(),count,[&](ImVec4 clip){
  if(drawnEarly){
   // Redraw the current hit's labels at the original positions. Keep the
   // underlying labels available when the pointer moves between queued frames.
   paint(clip,100,100,PaintPart::AboveItem);
   heldBorder(clip);
   return;
  }
  DrawOutsideTooltips(clip,reveal.data(),revealCount,[&](ImVec4 area){paint(area,100,100);});
  for(size_t i=0;i<revealCount;++i){
   DrawOutsideTooltips(intersection(clip,reveal[i]),reveal.data(),i,[&](ImVec4 area){
    DrawOutsideTooltips(area,&middle,1,[&](ImVec4 band){paint(band,84,96);});
    DrawOutsideTooltips(intersection(area,middle),&core,1,[&](ImVec4 band){paint(band,52,86);});
    if(Overlaps(area,core))paint(intersection(area,core),18,72);
   });
  }
  heldBorder(clip);
 });
 if (s.selection.item.IsValid() && s.selection.grid.IsValid()) {
  const auto gridClip = intersection(screenRect(s.selection.grid), viewport);
  const auto item = screenRect(s.selection.item);
  std::array<ImVec4, 13> selectionMasks{};
  size_t maskCount = 0;
  for (size_t i = 0; i < tooltips.count; ++i) selectionMasks[maskCount++] = screenRect(tooltips.rects[i]);
  if (s.selection.dropdown.IsValid()) selectionMasks[maskCount++] = screenRect(s.selection.dropdown);
  DrawOutsideTooltips(gridClip, selectionMasks.data(), maskCount, [&](ImVec4 clip) {
   p.d->PushClipRect({clip.x, clip.y}, {clip.z, clip.w}, true);
   PaintSelectionStyle(*p.d, item, s.selection.skin, s.selection.elapsed, s.selection.cycleMs);
   p.d->PopClipRect();
  });
 }
 // Search surfaces and their text use the same game tooltip masks.
 if (!s.searchShapes.empty() || !s.searchLabels.empty() || s.previewBox.IsValid()) {
  std::array<ImVec4,12> tooltipMasks{};
  for (size_t i = 0; i < tooltips.count; ++i) tooltipMasks[i] = screenRect(tooltips.rects[i]);
  const auto paintLabels = [&](const auto& labels, ImVec4 clip) {
   for (const auto& label : labels) {
    if (!Overlaps(screenRect(label.rect), clip) &&
         (!label.socketRing.IsValid() || !Overlaps(screenRect(label.socketRing), clip))) continue;
    p.ink = IM_COL32((label.color>>16)&255,(label.color>>8)&255,label.color&255,255);
    if (label.itemIcon && !label.text.empty()) p.SearchIcon(label.text.front(), label.rect);
    else p.SearchText(label.text, label.rect, label.rect.height * SearchLabelHeight, label.centered, label.socketRing);
   }
  };
  DrawOutsideTooltips(viewport, tooltipMasks.data(), tooltips.count, [&](ImVec4 clip) {
   p.d->PushClipRect({clip.x, clip.y}, {clip.z, clip.w}, true);
   for (const auto& shape : s.searchShapes) {
    const auto bounds = screenRect(shape.rect);
    if (!Overlaps(bounds, clip)) continue;
    const auto color = ImGui::ColorConvertFloat4ToU32({shape.color.r, shape.color.g, shape.color.b, shape.color.a});
    if (shape.border)
     p.d->AddRect({bounds.x, bounds.y}, {bounds.z, bounds.w}, color);
    else
     p.Fill(shape.rect, color);
   }
   paintLabels(s.searchLabels, clip);
   if (s.previewBox.IsValid() && Overlaps(screenRect(s.previewBox), clip)) {
    p.Fill(s.previewBox, IM_COL32(22, 22, 22, 255));
    paintLabels(s.previewLabels, clip);
   }
   p.d->PopClipRect();
  });
 }
 if(!loggedFrame){Info("Stash texture 0.4.1: forge material submitted through the shared GPU atlas (9-slice); skin follows grid_skin (classic / darkred).");loggedFrame=true;}
}catch(...){ready=false;Info("Stash texture: frame rendering failed; native interaction remains available.");}}
ClientV2 Client(){ClientV2 c{};c.structSize=ClientV2Size;c.version=ApiVersion2;c.owner=Owner;c.imguiAbiFingerprint=ImGuiAbiFingerprint;c.contextCreated=ContextCreated;c.contextDestroying=ContextDestroying;c.hostStopped=HostStopped;c.beforeFrame=BeforeFrame;c.render=Render;c.userData=&tokens[tokenIndex];return c;}
} // namespace
namespace {
bool localStarted{};uint64_t startedAt{};bool conflictLogged{};
void HostInfo(const char* message) noexcept {Info(message);}
void CloseLocal() noexcept {if(localStarted){StashStandalone::ShutdownD3D12ImGuiHostAndNotifyClients();localStarted=false;bound=false;ready=false;retry=false;}}
bool SiblingPluginExists(const wchar_t* file){wchar_t path[MAX_PATH]{};HMODULE self{};if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(&SiblingPluginExists),&self))return false;auto n=GetModuleFileNameW(self,path,MAX_PATH);if(!n||n>=MAX_PATH)return false;std::wstring name(path);auto slash=name.find_last_of(L"\\/");if(slash==std::wstring::npos)return false;name.resize(slash+1);name+=file;return GetFileAttributesW(name.c_str())!=INVALID_FILE_ATTRIBUTES;}
}
void Start(const D2RL::PluginContext* context,const StashSearch::NoteOptions& note,
           std::wstring_view extraSymbols) noexcept {try{
    noteOptions = note;
    searchExtraSymbols = extraSymbols;
    searchIconFile = context && context->pluginConfigPath && *context->pluginConfigPath
        ? std::wstring(context->pluginConfigPath) + L".search-icons.ttf" : std::wstring{};
}catch(...){return;}{std::lock_guard<std::mutex> lock(lifecycleMutex);logContext=context;lastPoll=0;startedAt=GetTickCount64();loggedMissing=false;conflictLogged=false;stopping=false;}Poll();}
void Poll() noexcept {std::lock_guard<std::mutex> lock(lifecycleMutex);if(stopping||!logContext)return;auto now=GetTickCount64();if(lastPoll&&now-lastPoll<1000)return;lastPoll=now;try{
 HMODULE module{};GetModuleHandleExW(0,L"d2rl-ruffneckk-mapsense.dll",&module);
 struct ModulePin {HMODULE value;~ModulePin(){if(value)FreeLibrary(value);}} pin{module};
 auto getter=module?reinterpret_cast<GetHostApiV2Fn>(GetProcAddress(module,"RuffnecKkMapSenseGetOverlayHostApi")):nullptr;
 auto api=getter?getter(ApiVersion2,HostApiV2Size):nullptr;
 const bool compatible=api&&api->version==ApiVersion2&&api->structSize>=HostApiV2Size&&api->imguiAbiFingerprint==ImGuiAbiFingerprint&&api->registerClient&&api->unregisterClient;
 const bool pending=!module&&now-startedAt<3000&&SiblingPluginExists(L"d2rl-ruffneckk-mapsense.dll");
 const bool foreign=GetModuleHandleW(L"d2rl-ruffneckk-floating-damage.dll")!=nullptr||SiblingPluginExists(L"d2rl-ruffneckk-floating-damage.dll");
 if(!StashEarly::Available()&&!SiblingPluginExists(L"stash-draw-trace.dll")){
  if(StashEarly::Start()) Info("Stash texture 0.4.28: layered native item rendering enabled for the verified client build.");
  else {
   static const char* previousStatus=nullptr;
   const auto* status=StashEarly::Status();
   if(status&&status!=previousStatus){Info(status);previousStatus=status;}
  }
 }
 const auto route=StashRenderer::Choose(module!=nullptr,compatible,pending,foreign);
 if(route==StashRenderer::Route::Shared){
  CloseLocal();bool reattach=retry.exchange(false);if(bound&&!reattach)return;if(reattach)tokenIndex^=1;auto c=Client();
  if(api->registerClient(&c)){host=api;bound=true;if(!loggedMissing){Info("Stash texture 0.4.1: compatible shared renderer selected; no extra DX12 hooks.");loggedMissing=true;}}else retry=true;
 }else if(route==StashRenderer::Route::Standalone){
  if(!localStarted){StashStandalone::D3D12ImGuiHostCallbacks callbacks{};callbacks.info=HostInfo;callbacks.warning=HostInfo;StashStandalone::InitializeD3D12ImGuiHost(callbacks);localStarted=true;auto c=Client();bound=StashStandalone::RegisterD3D12ImGuiClientV2(&c);Info("Stash texture 0.4.1: embedded standalone renderer selected; MapSense is not required.");}
  else {if(retry.exchange(false)){tokenIndex^=1;auto c=Client();bound=StashStandalone::RegisterD3D12ImGuiClientV2(&c);}StashStandalone::TryInstallD3D12ImGuiHooks();}
 }else {CloseLocal();ready=false;if(!conflictLogged&&(!pending||now-startedAt>=3000)){Info(route==StashRenderer::Route::Conflict?"Stash texture: another legacy DX12 overlay is active without a compatible shared host; native appearance retained to avoid competing hooks.":"Stash texture: shared renderer is present but its API is not ready or compatible; native appearance retained.");conflictLogged=true;}}
 }catch(...){retry=true;}}
void Stop() noexcept {std::lock_guard<std::mutex> lock(lifecycleMutex);stopping=true;ready=false;if(localStarted)CloseLocal();else if(bound){HMODULE module{};if(GetModuleHandleExW(0,L"d2rl-ruffneckk-mapsense.dll",&module)){auto getter=reinterpret_cast<GetHostApiV2Fn>(GetProcAddress(module,"RuffnecKkMapSenseGetOverlayHostApi"));auto current=getter?getter(ApiVersion2,HostApiV2Size):nullptr;if(current&&current->imguiAbiFingerprint==ImGuiAbiFingerprint)current->unregisterClient(Owner);FreeLibrary(module);}}bound=false;host=nullptr;retry=false;StashEarly::Stop();{std::lock_guard<std::mutex> lock(packetMutex);packet.reset();pendingTooltips.count=0;frameVisible=false;}logContext=nullptr;}
void RecordNativeTooltip(IntRect main,IntRect footer) noexcept {
 if(stopping)return;
 std::lock_guard<std::mutex> lock(packetMutex);
 for(const auto r:{main,footer}){
  if(!r.IsValid()||r.x < -32768||r.y < -32768||r.x > 32768||r.y > 32768||
     r.width > 32768||r.height > 32768||pendingTooltips.count==pendingTooltips.rects.size())continue;
  const auto first=pendingTooltips.rects.begin(),last=first+pendingTooltips.count;
  if(std::any_of(first,last,[&](IntRect other){return r.x==other.x&&r.y==other.y&&r.width==other.width&&r.height==other.height;}))continue;
  pendingTooltips.rects[pendingTooltips.count++]=r;
 }
}
bool Ready() noexcept {return ready.load();}
int MeasureSearchLabel(std::wstring_view text, int rowHeight) noexcept {
    if (text.empty() || rowHeight <= 0 || !Ready()) return 0;
    try {
        std::lock_guard<std::mutex> fonts(searchFontMutex);
        if (!Ready() || !labelFont) return 0;
        Painter painter{};
        const IntRect measureArea{0, 0, 1, rowHeight};
        const auto run = painter.SearchRun(text, measureArea, rowHeight * SearchLabelHeight);
        return static_cast<int>(std::ceil(painter.Measure(text, run).width()));
    } catch (...) {
        return 0;
    }
}
bool CanDrawSearchIcon(wchar_t glyph) noexcept {
    return Ready() && glyph >= firstItemIcon && glyph <= lastItemIcon &&
           searchIconLoaded[glyph - firstItemIcon].load(std::memory_order_relaxed);
}
bool HasSearchGlyph(wchar_t ch) noexcept {
    std::lock_guard<std::mutex> fonts(searchFontMutex);
    if (!Ready() || !searchLabelFont || ch == 0xE037) return false;
    return searchLabelFont->FindGlyphNoFallback(static_cast<ImWchar>(ch)) != nullptr;
}
void Invalidate() noexcept {StashEarly::Invalidate();std::lock_guard<std::mutex> lock(packetMutex);packet.reset();frameVisible=false;}
bool FrameVisible() noexcept {return frameVisible.load(std::memory_order_acquire);}
void Publish(Frame&& f){auto next=std::make_shared<const Frame>(std::move(f));StashEarly::SetHolding(next->layout.valid&&next->holdingItem);std::lock_guard<std::mutex> lock(packetMutex);frameVisible=next->layout.valid;packet=std::move(next);}
#ifdef STASH_TEXTURE_TEST
void TestSetNotes(const StashSearch::NoteOptions& note){noteOptions=note;}
void TestSetSearchIconFile(const wchar_t* path){searchIconFile=path;}
int TestNoteFace(std::wstring_view text,int* atlasSize){auto* font=PickFont(40.f,text,true);*atlasSize=static_cast<int>(font->FontSize);return noteFace&&font==noteFace?1:noteFallback&&font==noteFallback?2:0;}
void TestCreate(void* c){stopping=false;FrameContextV2 f{};f.imguiContext=c;ContextCreated(&f,nullptr);}
void TestRender(void* c){FrameContextV2 f{};f.imguiContext=c;Render(&f,nullptr);}
bool TestAtlasRect(int* x,int* y){if(rectIndex<0)return false;*x=atlasX;*y=atlasY;return true;}
bool TestMaterialValid(){return ready&&rgba.size()==size_t(ATLAS_W)*ATLAS_H*4&&ValidAtlas();}
bool TestAtlasPacked(){return atlasPacked;}
#endif
} // namespace

