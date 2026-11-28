#include "stash_search.h"
#include <sstream>
#include "search_selection_glow.hpp"
#include <cassert>
#include <cstdio>
#include <set>
using namespace StashGrid;
int main(){
 // Deposit shares the anchored pixel conversion with search and grid placement.
 const auto depositAt = StashSearch::ResolveReferencePosition({1660,1248},{2560,1440},2560,1440,
    {{1860,1260},1.0f},{{1900,1300},1.25f});
 if(depositAt.x!=1660 || depositAt.y!=1248) return 31;
 const auto scaledDeposit = StashSearch::ResolveReferencePosition({1660,1248},{2560,1440},1920,1080,
    {{1860,1260},1.0f},{{1400,945},0.75f});
 if(scaledDeposit.x!=1250 || scaledDeposit.y!=936) return 32;

 for(int h:{720,1080,1400,1440,2160})for(size_t pages:{size_t(1),size_t(2),size_t(35),size_t(200),size_t(205)}){
  const int width=h*16/9;auto grid=Compute(static_cast<int>(h*169.0/1440),width,h,h/2160.f,pages,0);assert(grid.valid);assert(grid.totalRows==(pages+2)/3);assert(grid.x+grid.width<=static_cast<int>(h*169.0/1440));
  std::set<size_t> seen;
  for(size_t scroll=0;scroll<=grid.totalRows-grid.visibleRows;++scroll){
   auto g=Compute(static_cast<int>(h*169.0/1440),width,h,h/2160.f,pages,scroll);assert(g.valid&&g.height+g.y<h);
   for(size_t row=0;row<g.visibleRows;++row)for(size_t col=0;col<3;++col){auto page=PageAt(row,col,g.scrollRow);if(page>=pages)continue;seen.insert(page);assert(g.x+g.padding+static_cast<int>(col)*(g.cellWidth+g.gap)+g.cellWidth<=g.x+g.width);}
  }
  assert(seen.size()==pages&&*seen.rbegin()==pages-1);
  for(size_t page=0;page<pages;++page){auto scroll=CenterScroll(page,grid.totalRows,grid.visibleRows);assert(page/3>=scroll&&page/3<scroll+grid.visibleRows);}
 }
 assert(!Compute(5,2560,1440,.667f,205,0).valid);
 StashSearch::StashSearchConfig cfg{};cfg.tabFlyoutExpanded=true;std::wstring longName;for(int i=0;i<6000;++i)longName+=L"符文";longName+=L"😀";
 cfg.sharedTabNames={{0,L"珠宝"},{34,L"暗金和绿色套装装备"},{204,longName}};
 const auto encoded=StashSearch::SerializeStashSearchConfig("unrelated = 7\n",cfg);assert(encoded.size()>16384);
 const auto parsed=StashSearch::ParseStashSearchConfig(encoded);assert(parsed.sharedTabNames.size()==3&&parsed.sharedTabNames.back().second==longName);assert(parsed.sharedTabNames[1].second==L"暗金和绿色套装装备");
 auto cleared=parsed;cleared.sharedTabNames.erase(cleared.sharedTabNames.begin());const auto re=StashSearch::ParseStashSearchConfig(StashSearch::SerializeStashSearchConfig(encoded,cleared));assert(re.sharedTabNames.size()==2);
 for(int h:{720,1080,1440,2160})for(size_t pages:{size_t(35),size_t(205)}) {
  const int w=h*16/9,left=h/5,right=w*3/5;const float scale=h/2160.f;
  auto split=ComputeSplit(left,right,w,h,scale,pages,58,55);
  assert(split.valid&&split.cellCount==pages);
  for(size_t i=0;i<pages;++i) {
   const auto& c=split.cells[i];assert(c.page==i&&c.width==std::lround(58*scale)&&c.height==std::lround(55*scale));
   assert(c.x>=0&&c.x+c.width<=w&&c.y>=0&&c.y+c.height<=h);
  }
  for(int cw:{32,100,240})for(int ch:{28,85,240}) {
   const auto g=Compute(left,w,h,scale,pages,0,cw,ch);assert(g.valid);
   assert(g.columns>=1&&g.columns<=Columns&&g.height+g.y<=h);
   if(pages==205&&ch==240) assert(!ComputeSplit(left,right,w,h,scale,pages,cw,ch).valid&&g.scrollbar);
   for(size_t i=0;i<pages;++i) {
    const auto start=CenterScroll(i,g.totalRows,g.visibleRows,g.columns);
    const auto row=i/g.columns-start,col=i%g.columns;
    assert(row<g.visibleRows&&PageAt(row,col,start,g.columns)==i);
    assert(g.padding+static_cast<int>(col)*(g.cellWidth+g.gap)+g.cellWidth<=g.width);
   }
  }
 }
 using namespace StashSearch;
 UiPoint p{};
 const PositionOptions off{PositionMode::Offset,14,-20}, panel{PositionMode::Panel,45,22};
 assert(ResolvePosition(false,panel,{10,20},.5f,{100,200},2,p)&&p.x==10&&p.y==20);
 assert(ResolvePosition(true,off,{10,20},.5f,{100,200},2,p)&&p.x==17&&p.y==10);
 assert(ResolvePosition(true,panel,{10,20},.5f,{100,200},2,p)&&p.x==190&&p.y==244);
 assert(!ResolvePosition(true,{PositionMode::Panel,-1,2},{10,20},1,{100,200},2,p)&&p.x==10);
 const std::string prefs="custom_positions = true\nsearch_position_mode = \"panel\"\nsearch_x = 456\ndeposit_y = -20\ngrid_right = 1, 3, auto, auto, 100, 56, 30\nnote_font = \"segoe\"\nnote_font_size = 16\nnote_bold = false\ndeposit_mode = \"builtin\"\n";
 const auto preferenceRoundTrip=ParseStashSearchConfig(SerializeStashSearchConfig(prefs,cfg));
 const auto& opt=preferenceRoundTrip.preferences;
 assert(opt.customPositions&&opt.search.mode==PositionMode::Panel&&opt.search.x==456&&opt.deposit.y==-20);
 assert(opt.right.cellWidth==100&&opt.right.cellHeight==56&&opt.right.rows==30&&opt.note.font==L"segoe"&&opt.note.pixelSize==16&&!opt.note.bold);
 assert(opt.depositMode==DepositMode::Builtin&&preferenceRoundTrip.sharedTabNames.back().second==longName);
 const std::string absoluteToml =
   "custom_positions = true\nsearch_position_mode = \"absolute\"\nsearch_x = -1200\nsearch_y = -73\n"
   "search_absolute_x = 623\nsearch_absolute_y = 171\nsearch_absolute_base_h = 1400\n"
   "deposit_position_mode = \"absolute\"\n";
 const auto absolute = ParseStashSearchConfig(SerializeStashSearchConfig(absoluteToml,cfg)).preferences;
 assert(absolute.search.mode==PositionMode::Absolute && absolute.search.x==-1200 && absolute.search.y==-73);
 assert(absolute.deposit.mode==PositionMode::Offset && absolute.searchAbsolute.baseHeight==1400);
 assert(ResolveAbsoluteSearchPosition(absolute.searchAbsolute,2560,1400,379,90,p) && p.x==623 && p.y==171);
 assert(ResolveAbsoluteSearchPosition(absolute.searchAbsolute,1920,1080,292,70,p) && p.x==481 && p.y==132);
 assert(ResolveAbsoluteSearchPosition(absolute.searchAbsolute,640,1080,292,70,p) && p.x==348 && p.y==132);
 assert(ResolveAbsoluteSearchPosition({623,1399,1400},2560,1400,379,90,p) && p.x==623 && p.y==1310);
 assert(!ResolveAbsoluteSearchPosition({},2560,1400,379,90,p));
 assert(!ResolveAbsoluteSearchPosition(absolute.searchAbsolute,2560,89,379,90,p));
 const std::string qhdToml =
   "search_box = [641, 176]\n"
   "grid_left = { enabled = false, at = [0, 14], columns = 3, cell_width = 98, cell_height = 86, rows = 23 }\n"
   "grid_right = { rows = 20, at = [1199, 41], columns = 3, enabled = true, cell_width = 110, cell_height = 89 }\n"
   "custom_positions = true\ndeposit_custom_position = false\n";
 const auto qhd = ParseStashSearchConfig(SerializeStashSearchConfig(qhdToml,cfg)).preferences;
 assert(qhd.searchBox && qhd.searchBox->x==641 && qhd.searchBox->y==176);
 assert(qhd.left.referencePosition && !qhd.left.enabled && qhd.left.originX==0 && qhd.left.originY==14 &&
        qhd.left.columns==3 && qhd.left.rows==23 && qhd.left.cellWidth==98 && qhd.left.cellHeight==86);
 assert(qhd.right.referencePosition && qhd.right.enabled && qhd.right.originX==1199 && qhd.right.originY==41 &&
        qhd.right.columns==3 && qhd.right.rows==20 && qhd.right.cellWidth==110 && qhd.right.cellHeight==89);
 assert(qhd.customPositions && qhd.depositCustomPosition.has_value() && !*qhd.depositCustomPosition);
 const auto badQhd = ParseStashSearchConfig(
   "search_box = [-1, 176]\ngrid_right = { enabled = true, at = [1, 2], columns = 3, cell_width = auto, cell_height = 89, rows = 20 }\n").preferences;
 assert(!badQhd.searchBox && !badQhd.right.referencePosition && !badQhd.right.enabled);
 const ReferenceStashAnchor qhdAnchor{{220,271},.5f}, smaller{{165,204},.375f}, moved{{235,204},.375f};
 UiPoint position = ResolveReferencePosition({1199,41},{},2560,1440,qhdAnchor,moved);
 assert(position.x == 1199 && position.y == 41);
 position = ResolveReferencePosition({1199,41},{},1920,1080,qhdAnchor,smaller);
 assert(position.x == 899 && position.y == 31);
 position = ResolveReferencePosition({1199,41},{},1920,1080,qhdAnchor,moved);
 assert(position.x == 969 && position.y == 31);
 position = ResolveReferencePosition({1199,41},{},1920,1080,{},moved);
 assert(position.x == 899 && position.y == 31);
 RailRequest exact{};
 exact.absolute=true;exact.exactOrigin=true;exact.originY=14;exact.clientW=2560;exact.clientH=1440;
 exact.columns=3;exact.rows=23;exact.cellWidth=98;exact.cellHeight=86;exact.pages=200;
 const auto zeroX = PlanRail(2.f/3.f,exact);
 assert(zeroX.valid && zeroX.CellX(0)==0 && zeroX.CellY(0)==14);
 exact.originX=1199;exact.originY=41;exact.cellWidth=110;exact.cellHeight=89;exact.rows=20;
 const auto rightQhd = PlanRail(2.f/3.f,exact);
 assert(rightQhd.valid && rightQhd.CellX(0)==1199 && rightQhd.CellY(0)==41 && rightQhd.visibleColumns==3);
 const std::string measured1080 =
   "search_box = [500, 150]\n"
   "grid_left = { enabled = true, at = [50, 30], columns = 3, cell_width = 98, cell_height = 86, rows = 23 }\n"
   "grid_right = { enabled = true, at = [1920, 30], columns = 3, cell_width = 110, cell_height = 89, rows = 20 }\n"
   "layout_measured_at = [1920, 1080]\n";
 const auto at1080 = ParseStashSearchConfig(SerializeStashSearchConfig(measured1080,cfg)).preferences;
 assert(at1080.layoutMeasuredAt.width == 1920 && at1080.layoutMeasuredAt.height == 1080);
 assert(at1080.searchBox && at1080.searchBox->x == 500 && at1080.searchBox->y == 150);
 assert(at1080.left.enabled && !at1080.right.enabled);
 position = ResolveReferencePosition(*at1080.searchBox, at1080.layoutMeasuredAt, 1920, 1080, smaller, moved);
 assert(position.x == 500 && position.y == 150);
 position = ResolveReferencePosition(*at1080.searchBox, at1080.layoutMeasuredAt, 2560, 1440, smaller, qhdAnchor);
 assert(position.x == 667 && position.y == 199);
 position = ResolveReferencePosition(*at1080.searchBox, at1080.layoutMeasuredAt, 2560, 1440, {}, qhdAnchor);
 assert(position.x == 667 && position.y == 200);
 const auto measured4k = ParseStashSearchConfig("search_box = [3000, 1500]\nlayout_measured_at = [3840, 2160]\n").preferences;
 assert(measured4k.searchBox && measured4k.searchBox->x == 3000 && measured4k.searchBox->y == 1500);
 assert(qhd.layoutMeasuredAt == LayoutResolution{});
 assert(ParseStashSearchConfig("").preferences.searchEnabled);
 assert(ParseStashSearchConfig("").preferences.searchPreviewEnabled);
 assert(!ParseStashSearchConfig("search_preview_enabled = false\n").preferences.searchPreviewEnabled);
 assert(!ParseStashSearchConfig(SerializeStashSearchConfig("search_preview_enabled = false\n", cfg)).preferences.searchPreviewEnabled);
 assert(SearchPreviewColumnWidth(false, 80, 9) == 0);
 assert(SearchPreviewColumnWidth(true, 80, 9) == 89);
 assert(SearchSocketLabel(2, StashUi::Language::English) == L"2 Sockets" && SearchSocketLabel(1, StashUi::Language::English) == L"1 Socket");
 assert(SearchSocketLabel(2, StashUi::Language::SimplifiedChinese) == L"2孔");
 assert(SearchSocketLabel(2, StashUi::Language::TraditionalChinese) == L"2孔");
 for (auto language : {StashUi::Language::Japanese, StashUi::Language::Korean, StashUi::Language::Russian}) {
     assert(StashUi::UsesSocketRing(language) && SearchSocketLabel(12, language) == L"12");
     assert(StashUi::Text(language).preview != L"Preview");
 }
 assert(StashUi::SocketRingDiameter(30) > StashUi::SocketRingDiameter(20));
 std::istringstream loader("\xEF\xBB\xBF[d2rloader]\r\ntext_locale = 'jaJP' # text only\r\naudio_locale = \"enUS\"");
 assert(StashUi::ReadLoaderLanguage(loader) == StashUi::Language::Japanese);
 assert(!ParseStashSearchConfig("search_enabled = false\n").preferences.searchEnabled);
 assert(!ParseStashSearchConfig(SerializeStashSearchConfig("search_enabled = false\n",cfg)).preferences.searchEnabled);
 const auto searchWidth = ParseStashSearchConfig("search_width = 780\n").preferences;
 assert(searchWidth.searchWidth == 780);
 assert(ParseStashSearchConfig("search_width = 279\n").preferences.searchWidth == 0);
 assert(ParseStashSearchConfig("").preferences.searchWidth == 0);
 assert(ParseStashSearchConfig("").preferences.searchGlowCycleMs == 1800);
 assert(ParseStashSearchConfig("").preferences.GoldOrbitCycleMs() == 2250);
 const auto names = ParseStashSearchConfig(
     "search_name_mode = \"original\"\nsearch_extra_symbols = [\"★\", '☆', \"#\", \",\", \"㆕\",] # comment\n");
 assert(names.preferences.searchOriginalNames && names.preferences.searchExtraSymbols == L"★☆#,㆕");
 assert(!ParseStashSearchConfig("search_name_mode = \"adaptive\"\n").preferences.searchOriginalNames);
 assert(ParseStashSearchConfig("search_gold_orbit_speed_percent = 100\n").preferences.GoldOrbitCycleMs() == 1800);
 assert(ParseStashSearchConfig("search_gold_orbit_speed_percent = 50\nsearch_glow_cycle_ms = 2200\n").preferences.GoldOrbitCycleMs() == 4400);
 assert(ParseStashSearchConfig("search_gold_orbit_speed_percent = 0\n").preferences.GoldOrbitCycleMs() == 2250);
 assert(FormatSearchHeading(L"孤儿的号令", true, 37, StashUi::Text(StashUi::Language::SimplifiedChinese)) == L"[套装]-孤儿的号令  ·  共享 38");
 assert(ParseStashSearchConfig("").preferences.searchSelectionSkin == SearchSelectionSkin::GoldEmbers);
 assert(ParseStashSearchConfig("search_selection_skin = \"gold-orbit\"\n").preferences.searchSelectionSkin == SearchSelectionSkin::GoldOrbit);
 const auto starlight = "search_selection_skin = \"ice-starlight\"\n";
 assert(ParseStashSearchConfig(SerializeStashSearchConfig(starlight, cfg)).preferences.searchSelectionSkin == SearchSelectionSkin::IceStarlight);
 assert(ParseStashSearchConfig("search_selection_skin = \"invalid\"\n").preferences.searchSelectionSkin == SearchSelectionSkin::GoldEmbers);
 assert(ParseStashSearchConfig("search_glow_cycle_ms = 2400\n").preferences.searchGlowCycleMs == 2400);
 assert(ParseStashSearchConfig("search_glow_cycle_ms = 0\n").preferences.searchGlowCycleMs == 1800);
 assert(ParseStashSearchConfig("search_arrow_cycle_ms = 1200\n").preferences.searchGlowCycleMs == 1200);
 assert(ParseStashSearchConfig("search_glow_cycle_ms = 900\nsearch_arrow_cycle_ms = 1200\n").preferences.searchGlowCycleMs == 900);
 assert(ParseStashSearchConfig(SerializeStashSearchConfig("search_glow_cycle_ms = 900\n",cfg)).preferences.searchGlowCycleMs == 900);
 // Exercise the same emitted rectangles used in-game, including a one-cell edge item.
 for (const IntRect item : {IntRect{0, 0, 59, 59}, IntRect{59, 59, 59, 59}, IntRect{122, 122, 120, 180}}) {
  const IntRect grid{0, 0, 400, 400};
  const auto sample = [&](uint64_t tick) {
   uint64_t digest = 0;
   bool hasOutsideGlow = false;
   int brightEmbers = 0;
   int strongBorderStrips = 0;
   PaintSearchSelection(item, grid, tick, 1800, [&](IntRect rect, Color4f color) {
    assert(grid.Contains(rect.x, rect.y));
    assert(grid.Contains(rect.x + rect.width - 1, rect.y + rect.height - 1));
    assert(color.a > 0.f && color.a <= 1.f);
    const bool outside = !item.Contains(rect.x, rect.y);
    hasOutsideGlow |= outside;
    if (outside && rect.width == 1 && rect.height == 1 && color.g == .87f) {
     assert(color.a <= .70f);
     if (color.a >= .45f) ++brightEmbers;
    }
    if (!outside && rect.height == 1 && rect.width >= item.width - 4 &&
        rect.y >= item.y && rect.y <= item.y + 2 && color.a >= .6f) ++strongBorderStrips;
    digest = digest * 31 + rect.x + 11 * rect.y + 101 * rect.width + 1001 * rect.height +
             static_cast<uint64_t>(10000 * color.a);
   });
   assert(hasOutsideGlow && brightEmbers >= 4 && strongBorderStrips >= 3);
   return digest;
  };
  assert(sample(0) == sample(1800));
  assert(sample(0) != sample(450));
 }
 assert(ParseStashSearchConfig(SerializeStashSearchConfig("search_width = 584\n",cfg)).preferences.searchWidth == DefaultSearchWidth);
 const auto invalid=ParseStashSearchConfig("grid_right = 1, 3, auto, auto, -1, 999, 0\n");
 assert(invalid.preferences.right.cellWidth==0&&invalid.preferences.right.cellHeight==0&&invalid.preferences.right.rows==0);
 for(int h : {1080,1440}) {
  const int w=h*16/9;
  const float scale=h/2160.f;
  const int stashLeft=static_cast<int>(221*h/1440.);
  const int stashRight=static_cast<int>(1191*h/1440.);
  const int inventoryLeft=static_cast<int>(1563*h/1440.);
  const auto original=ComputeSplit(stashLeft,stashRight,w,h,scale,200);
  const auto automatic=ComputeSplit(stashLeft,stashRight,w,h,scale,200,0,0,inventoryLeft);
  assert(original.valid&&automatic.valid&&automatic.cellWidth==original.cellWidth);
  assert(automatic.left.width==original.left.width&&automatic.right.width==original.right.width);
  const auto requested=ComputeSplit(stashLeft,stashRight,w,h,scale,200,90,0,inventoryLeft);
  assert(requested.valid&&requested.cellWidth==std::lround(90*scale));
  assert(!ComputeSplit(stashLeft,stashRight,w,h,scale,200,100,0,inventoryLeft).valid);
  const auto closedInventory=ComputeSplit(stashLeft,stashRight,w,h,scale,200,90);
  assert(closedInventory.valid);
  assert(closedInventory.cells[0].width==std::lround(90*scale));
  assert(closedInventory.cells[78].width==std::lround(80*scale));
  assert(!ComputeSplit(stashLeft,stashRight,w,h,scale,200,90,0,requested.right.x+20).valid);
  assert(requested.right.x+requested.right.width<inventoryLeft&&requested.left.width<stashLeft);
  assert(requested.cells[78].y==requested.cells[82].y&&requested.cells[83].y>requested.cells[78].y);
  for(size_t i=0;i<requested.cellCount;++i)assert(requested.cells[i].page==i);
  const auto scroll=Compute(stashLeft,w,h,scale,205,1000,240,240);
  assert(scroll.valid&&scroll.scrollbar&&scroll.columns==1);
  assert(PageAt(204-scroll.scrollRow,0,scroll.scrollRow,scroll.columns)==204);
 }
 const auto legacyAuto=ParseStashSearchConfig("grid_right = 1, 3, auto, auto, auto, auto, auto\nnote_font_size = 0\n");
 const std::string explicitAuto="grid_right = 1, 3, auto, auto, \"auto\", 'auto', auto\nnote_font_size = \"auto\"\n";
 const auto newerAuto=ParseStashSearchConfig(explicitAuto);
 assert(newerAuto.preferences.right.cellWidth==legacyAuto.preferences.right.cellWidth&&newerAuto.preferences.right.cellWidth==0);
 assert(newerAuto.preferences.right.cellHeight==legacyAuto.preferences.right.cellHeight&&newerAuto.preferences.right.cellHeight==0);
 assert(newerAuto.preferences.note.pixelSize==legacyAuto.preferences.note.pixelSize&&newerAuto.preferences.note.pixelSize==0);
 // Exact inputs reported in-game must no longer resolve to automatic dimensions.
 const auto shot1=ParseStashSearchConfig("grid_snap = false\ngrid_right = 1, 3, auto, auto, 130, auto, 30\n");
 const auto shot4=ParseStashSearchConfig("grid_snap = false\ngrid_right = 1, 3, auto, auto, 200, 150, 30\n");
 assert(shot1.preferences.right.cellWidth==130&&shot1.preferences.right.cellHeight==0);
 assert(shot4.preferences.right.cellWidth==200&&shot4.preferences.right.cellHeight==150);
 const auto narrow=ParseStashSearchConfig("grid_right = 1, 2, auto, auto, 50, 55, 9\nnote_font_size = \"12\"\n");
 assert(narrow.preferences.right.cellWidth==50&&narrow.preferences.right.cellHeight==55&&narrow.preferences.note.pixelSize==12);
 const auto bad=ParseStashSearchConfig("grid_right = 1, 2, auto, auto, 5000, 150px, 999\nnote_font_size = \"37\"\n");
 assert(bad.preferences.right.cellWidth==0&&bad.preferences.right.cellHeight==0&&bad.preferences.note.pixelSize==0);
 const auto retired=ParseStashSearchConfig("grid_scroll_enabled = true\ngrid_max_rows = 20\ngrid_cell_width = 99\n");
 assert(retired.preferences.right.cellWidth==0&&retired.preferences.right.rows==0);
 constexpr float screenScale=1440.f/2160;
 // Native storage starts at x=221 in the 2560x1440 screenshot fixture.
 const auto scrollAt=[&](int width,int height=0) {
  return Compute(204,2560,1440,screenScale,200,0,width,height,217);
 };
 const auto splitAt=[&](int width) {
  return ComputeSplit(220,1192,2560,1440,screenScale,200,width,0,1560);
 };
 const auto split99=splitAt(99);
 assert(split99.valid&&split99.cellCount==200&&!splitAt(100).valid);
 assert(split99.cells[77].width==66&&split99.cells[78].width==60);
 assert(split99.cells[78].y==split99.cells[82].y&&split99.cells[83].y>split99.cells[82].y);
 assert(split99.right.x+split99.right.width<=1556);
 for(size_t page=0;page<split99.cellCount;++page)assert(split99.cells[page].page==page);
 for (const auto [width, columns] : {std::pair{91,3}, {99,3}, {100,2}, {149,2}, {150,1}, {200,1}, {240,1}}) {
  const auto layout=scrollAt(width);
  assert(layout.valid&&layout.scrollbar&&layout.columns==static_cast<size_t>(columns));
  assert(layout.cellWidth==std::lround(width*screenScale));
  const int gridEnd=layout.x+layout.padding+columns*layout.cellWidth+(columns-1)*layout.gap;
  const int scrollbarX=layout.x+layout.width-layout.padding-layout.scrollWidth;
  assert(gridEnd<=204&&scrollbarX>=gridEnd+layout.gap&&layout.x+layout.width<=217);
 }
 assert(scrollAt(shot1.preferences.right.cellWidth).columns==2);
 const auto shot4Scroll=scrollAt(shot4.preferences.right.cellWidth,shot4.preferences.right.cellHeight);
 assert(shot4Scroll.valid&&shot4Scroll.columns==1&&shot4Scroll.scrollbar);
 assert(shot4Scroll.rowHeight-shot4Scroll.gap==100);
 const auto tooWide=Compute(70,2560,1440,screenScale,200,0,240,0,83);
 assert(tooWide.valid&&tooWide.columns==1&&tooWide.cellWidth<std::lround(240*screenScale));
 puts("PASS: requested width preserved with 3/2/1 columns, screenshot transitions, gutter scrollbar and final one-column clamp.");
 // 0.4 seven-slot records: comma lists, optional brackets, both comma widths
 const GridPreferences gridCfg = ParseStashSearchConfig(
   "grid_snap = false\n"
   "grid_left = 0, auto, auto, auto, auto, auto, auto\n"
   "grid_right = 1, 3, 1199, 150, 99, auto, 23\n").preferences;
 assert(!gridCfg.snap&&gridCfg.right.enabled&&gridCfg.right.columns==3);
 assert(gridCfg.right.originX==1199&&gridCfg.right.originY==150);
 assert(gridCfg.right.cellWidth==99&&gridCfg.right.cellHeight==0&&gridCfg.right.rows==23);
 assert(!gridCfg.left.enabled&&gridCfg.left.columns==0&&gridCfg.left.rows==0);
 const GridPreferences bracketed = ParseStashSearchConfig("grid_right = [1, 2]\n").preferences;
 assert(bracketed.right.enabled&&bracketed.right.columns==2&&bracketed.right.rows==0);
 const GridPreferences chinese = ParseStashSearchConfig(
   "grid_right = 1\xEF\xBC\x8C" "4\xEF\xBC\x8C" "100\xEF\xBC\x8C" "200\n").preferences;
 assert(chinese.right.enabled&&chinese.right.columns==4);
 assert(chinese.right.originX==100&&chinese.right.originY==200);
 const GridPreferences defaultsCfg = ParseStashSearchConfig("").preferences;
 assert(defaultsCfg.snap&&defaultsCfg.right.enabled&&!defaultsCfg.left.enabled);
 // 0.4.1 skin switch: default classic, darkred opt-in, unknown values keep the default.
 assert(defaultsCfg.skin==GridSkin::Classic);
 assert(ParseStashSearchConfig("grid_skin = \"darkred\"\n").preferences.skin==GridSkin::DarkRed);
 assert(ParseStashSearchConfig("grid_skin = \"darkred-lite\"\n").preferences.skin==GridSkin::DarkRed);
 assert(ParseStashSearchConfig("grid_skin = \"darkred-ultra\"\n").preferences.skin==GridSkin::DarkRedUltra);
 assert(ParseStashSearchConfig("grid_skin = \"classic\"\n").preferences.skin==GridSkin::Classic);
 assert(ParseStashSearchConfig("grid_skin = \"nonsense\"\n").preferences.skin==GridSkin::Classic);
 // Switching skin must not disturb layout values.
 const GridPreferences skinAndLayout = ParseStashSearchConfig(
   "grid_skin = \"darkred\"\ngrid_right = 1, 3, 1199, 41, 99, 80, 15\n").preferences;
 assert(skinAndLayout.skin==GridSkin::DarkRed&&skinAndLayout.right.columns==3&&
        skinAndLayout.right.originX==1199&&skinAndLayout.right.cellHeight==80&&skinAndLayout.right.rows==15);
 for (const int height : {720,1080,1440,2160}) {
  const float scale=height/2160.f;
  const int viewportWidth=height*16/9;
  for (const bool onRight : {false,true}) {
   const int railLeft=onRight?static_cast<int>(1245*height/1440.f):0;
   const int cellLimit=static_cast<int>((onRight?1556:204)*height/1440.f);
   const int trackLimit=static_cast<int>((onRight?1556:217)*height/1440.f);
   const auto maxColumns=static_cast<size_t>(onRight?5:3);
   for(size_t columns=1;columns<=maxColumns;++columns) {
    for (const int width : {0,80,150,240}) {
     constexpr size_t pageCount=512;
     const auto first=Compute(cellLimit,viewportWidth,height,scale,pageCount,0,width,0,trackLimit,columns,railLeft);
     const auto last=Compute(cellLimit,viewportWidth,height,scale,pageCount,pageCount,width,0,trackLimit,columns,railLeft);
     assert(first.valid&&first.scrollbar&&first.columns==columns&&first.scrollRow==0&&first.x==railLeft);
     assert(last.valid&&last.columns==columns&&last.scrollRow==last.totalRows-last.visibleRows);
     const int gridEnd=first.x+first.padding+static_cast<int>(columns)*first.cellWidth+static_cast<int>(columns-1)*first.gap;
     assert(gridEnd<=cellLimit&&first.x+first.width<=trackLimit);
     assert(PageAt(last.visibleRows-1,(pageCount-1)%columns,last.scrollRow,last.columns)==pageCount-1);
     if(width==240&&columns==maxColumns)assert(first.cellWidth<std::lround(width*scale));
    }
   }
  }
 }
 const auto forcedFit=Compute(204,2560,1440,screenScale,3,99,240,0,217,3);
 assert(forcedFit.valid&&forcedFit.columns==3&&!forcedFit.scrollbar&&forcedFit.scrollRow==0);
 puts("PASS: opt-in 1-3 left or 1-5 right columns, safe width and last-page scrolling from 720p to 2160p.");
 const auto savedAuto=SerializeStashSearchConfig(explicitAuto,cfg);
 assert(savedAuto.find(explicitAuto)!=std::string::npos);
 puts("PASS: 1080p/1440p width clamping at both panel edges, 3+5 and 200 pages, default geometry, legacy and explicit auto.");
 puts("PASS: configurable dimensions at four resolutions, split and scroll to every page, both coordinate systems, preferences survive name saves.");
 puts("PASS: 1/2/35/200/205 pages, 720-2160 geometry, all pages reachable, centered scroll, long Chinese/emoji names >16KB, clearing names.");

 // 0.4 rail engine: written numbers are honoured verbatim, `auto` slots are the
 // only thing derived, and overflow grows a scrollbar instead of shrinking cells.
 {
  const int clientW=2560, clientH=1440;
  const float scale=1440.f/2160.f;

  // literal origin, five columns, row count wins over the bottom edge
  RailRequest req{};
  req.clientW=clientW;req.clientH=clientH;req.pages=205;
  req.columns=5;req.rows=26;req.cellWidth=99;req.originX=200;req.originY=130;
  req.absolute=true;req.availW=clientW-200;req.availH=clientH-130;
  const auto custom=PlanRail(scale,req);
  assert(custom.valid&&custom.columns==5);
  assert(custom.CellX(0)==200&&custom.CellY(0)==130);
  assert(custom.visibleRows==26&&custom.scrollbar&&custom.totalRows==41);

  // a request that is too wide scrolls sideways instead of shedding columns
  RailRequest wide{};
  wide.clientW=clientW;wide.clientH=clientH;wide.pages=205;
  wide.columns=3;wide.rows=20;wide.cellWidth=99;
  wide.absolute=false;wide.anchorRightEdge=true;wide.anchorX=78;wide.anchorY=100;
  wide.availW=78;wide.availH=1320;
  const auto squeezed=PlanRail(scale,wide);
  assert(squeezed.valid&&squeezed.columns==3);
  assert(squeezed.cellWidth==std::lround(99*scale));
  assert(squeezed.visibleColumns==1&&squeezed.scrollbarH);
  assert(ComputeRailScrollH(squeezed).valid);

  // rows are not clipped by the window: the rail scrolls instead
  RailRequest low=req;
  low.rows=40;low.originY=1200;low.availH=clientH-1200;
  const auto clipped=PlanRail(scale,low);
  assert(clipped.valid&&clipped.rows==40);
  assert(clipped.visibleRows<40&&clipped.scrollbar);
  assert(clipped.y+clipped.height<=clientH);

  // anchored rail pins its own right edge
  RailRequest anchored{};
  anchored.clientW=clientW;anchored.clientH=clientH;anchored.pages=205;
  anchored.columns=3;anchored.rows=26;anchored.anchorRightEdge=true;
  anchored.anchorX=600;anchored.anchorY=120;anchored.availW=600;anchored.availH=1320;
  const auto anchoredRail=PlanRail(scale,anchored);
  assert(anchoredRail.valid&&anchoredRail.x+anchoredRail.width==600&&anchoredRail.x>=0);

  // an origin that lands off screen is reset to the top-left corner
  RailRequest outside=req;
  outside.originX=3000;
  const auto reset=PlanRail(scale,outside);
  assert(reset.valid&&reset.x>=0&&reset.y>=0&&reset.x<clientW&&reset.y<clientH);

  // everything auto: one rail fills the gap and adds a bar only when it overflows
  RailRequest autoReq{};
  autoReq.clientW=clientW;autoReq.clientH=clientH;autoReq.pages=205;
  autoReq.anchorX=1150;autoReq.anchorY=148;autoReq.availW=335;autoReq.availH=1045;
  const auto autoRail=PlanRail(scale,autoReq);
  assert(autoRail.valid&&autoRail.columns>=1&&autoRail.rows>=1);
  assert(autoRail.x==1150);
  RailRequest few=autoReq;few.pages=6;
  const auto fewRail=PlanRail(scale,few);
  assert(fewRail.valid&&!fewRail.scrollbar&&!fewRail.scrollbarH);

  // 480 pages, every page reachable by scrolling the rail
  RailRequest tall{};
  tall.clientW=clientW;tall.clientH=clientH;tall.pages=480;
  tall.columns=8;tall.rows=60;tall.cellWidth=80;tall.absolute=true;
  tall.originX=1200;tall.originY=100;tall.availW=clientW-1200;tall.availH=clientH-100;
  const auto tallRail=PlanRail(scale,tall);
  assert(tallRail.valid&&tallRail.visibleRows==60);
  std::set<size_t> seen;
  for(size_t scroll=0;scroll<=tallRail.totalRows-tallRail.visibleRows;++scroll){
   RailRequest s2=tall;s2.scrollRow=scroll;
   const auto rail=PlanRail(scale,s2);
   for(size_t row=0;row<rail.visibleRows;++row)for(size_t col=0;col<rail.visibleColumns;++col){
    const size_t page=(rail.scrollRow+row)*static_cast<size_t>(rail.columns)+rail.scrollCol+col;
    if(page<480)seen.insert(page);
   }
  }
  assert(seen.size()==480&&*seen.rbegin()==479);
  puts("PASS: 0.4 rail engine - literal numbers, no shrinking, two axis scrolling, origin reset, 480 pages reachable.");
 }
}
