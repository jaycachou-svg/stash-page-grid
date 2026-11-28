#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <array>
namespace StashGrid {
inline constexpr std::size_t Columns=3;
inline constexpr std::size_t MaxRows=40;
struct Layout {int x{},y{},width{},height{},padding{},rowHeight{},cellWidth{},gap{},scrollWidth{};std::size_t totalRows{},visibleRows{},scrollRow{},columns=Columns;bool valid{},scrollbar{};};
inline Layout Compute(int stashLeft,int clientW,int clientH,float scale,std::size_t pages,std::size_t scroll,int customWidth=0,int customHeight=0,int scrollbarLimit=0,
                      std::size_t fixedColumns=0,int railLeft=0) noexcept {
 Layout l{};if(!std::isfinite(scale)||scale<=0||clientW<=0||clientH<=0||!pages)return l;
 auto px=[&](int v){return std::max(1,static_cast<int>(std::round(v*scale)));};
 l.x=px(6);l.y=px(8);l.padding=px(5);l.gap=px(2);l.rowHeight=px(76);l.scrollWidth=px(12);
 const bool useCustomRail=customWidth>0 || fixedColumns>0;
 const int availableWidth=std::min(clientW,stashLeft)-(fixedColumns>0 ? railLeft : l.x)-px(4);
 l.width=useCustomRail ? availableWidth : std::min(px(300),availableWidth);
 if(l.width<(useCustomRail ? px(28) : px(120)))return l;
 const int avail=clientH-l.y-px(80)-(useCustomRail ? px(3) : l.padding)*2;
 if(customHeight>0 && avail>l.gap)l.rowHeight=std::min(px(customHeight)+l.gap,avail);
 if(avail<l.rowHeight)return l;
 const auto fitRows=std::min(MaxRows,static_cast<std::size_t>(avail/l.rowHeight));
 if(useCustomRail){
  l.x=railLeft;
  l.padding=px(3);
  const int cellLimit=std::min(clientW,stashLeft)-l.x;
  const int trackLimit=scrollbarLimit>0 ? std::min(clientW,scrollbarLimit)-l.x : cellLimit;
  const int cellRoom=cellLimit-2*l.padding;
  const int roomWithTrack=std::min(cellRoom,trackLimit-2*l.padding-l.scrollWidth-l.gap);
  if(fixedColumns>0){
   l.columns=fixedColumns;
   const bool needsTrack=pages>fitRows*l.columns;
   const int room=needsTrack ? roomWithTrack : cellRoom;
   const int columns=static_cast<int>(l.columns);
   const int maxCellWidth=(room-(columns-1)*l.gap)/columns;
   l.cellWidth=std::min(px(customWidth>0 ? customWidth : 80),maxCellWidth);
  }else{
   if(roomWithTrack<px(28))return l;
   l.cellWidth=std::min(px(customWidth),roomWithTrack);
   l.columns=std::min(Columns,static_cast<std::size_t>((roomWithTrack+l.gap)/(l.cellWidth+l.gap)));
  }
 }
 l.totalRows=(pages+l.columns-1)/l.columns;
 l.visibleRows=std::min(l.totalRows,fitRows);if(!l.visibleRows)return l;
 l.scrollRow=std::min(scroll,l.totalRows-l.visibleRows);l.scrollbar=l.totalRows>l.visibleRows;
 if(useCustomRail){
  const int cols=static_cast<int>(l.columns);
  l.width=cols*l.cellWidth+(cols-1)*l.gap+l.padding*2+(l.scrollbar?l.scrollWidth+l.gap:0);
 }else{
  l.cellWidth=(l.width-l.padding*2-l.gap*2-(l.scrollbar?l.scrollWidth+l.gap:0))/3;
 }
 if(l.cellWidth<px(28))return l;
 l.height=static_cast<int>(l.visibleRows)*l.rowHeight+l.padding*2;l.valid=l.x+l.width<=clientW&&l.y+l.height<=clientH;return l;
}
inline std::size_t PageAt(std::size_t row,std::size_t col,std::size_t scroll,std::size_t columns=Columns) noexcept {return (row+scroll)*columns+col;}
inline std::size_t CenterScroll(std::size_t page,std::size_t totalRows,std::size_t visibleRows,std::size_t columns=Columns) noexcept {
 if(!visibleRows||!columns||totalRows<=visibleRows)return 0;const auto target=page/columns;const auto half=(visibleRows-1)/2;return std::min(target>half?target-half:0,totalRows-visibleRows);
}
}

namespace StashGrid {
inline constexpr size_t SplitRows=26, SplitLeftColumns=3, SplitRightColumns=5;
inline constexpr int CustomStorageInset=24;
inline constexpr int ScrollbarStorageInset=4;
struct SplitCell {int x{},y{},width{},height{};size_t page{};};
struct SplitBox {int x{},y{},width{},height{};};
struct SplitLayout {bool valid{};SplitBox left{},right{};int cellWidth{},rowHeight{};size_t cellCount{};std::array<SplitCell,208> cells{};};
// Coordinates come from the native storage grid and inventory panel.
inline SplitLayout ComputeSplit(int storageLeft,int storageRight,int clientW,int clientH,float scale,size_t pages,
                               int customWidth=0,int customHeight=0,int inventoryLeft=0) noexcept {
 SplitLayout l{};
 if(!std::isfinite(scale)||scale<=0||clientW<=0||clientH<=0||storageLeft<=0||storageRight<=storageLeft||storageRight>=clientW||!pages||pages>208)return l;
 auto px=[&](int v){return std::max(1,static_cast<int>(std::round(v*scale)));};
 const int pad=px(3),gap=px(2),rightX=storageRight+px(80),top=std::max(4,px(12));
 const bool hasRight=pages>SplitRows*SplitLeftColumns;
 const int leftLimit=storageLeft-px(customWidth>0 ? CustomStorageInset : 36);
 int rightLimit=clientW-px(3);
 if(customWidth>0 && hasRight) {
  // With no reliable inventory position, use at most the original 80-unit rail.
  const int inventoryLimit=inventoryLeft>0
      ? inventoryLeft-px(6)
      : rightX+5*px(80)+4*gap+2*pad;
  rightLimit=std::min(rightLimit,inventoryLimit);
 }
 const int maxLeftCell=(leftLimit-2*pad-2*gap)/3;
 const int maxRightCell=(rightLimit-rightX-2*pad-4*gap)/5;
 int leftCellWidth=std::min(px(80),maxLeftCell);
 if(hasRight)leftCellWidth=std::min(leftCellWidth,maxRightCell);
 if(customWidth>0)leftCellWidth=px(customWidth);
 const int rightCellWidth=hasRight ? std::min(leftCellWidth,maxRightCell) : 0;
 const int minCellWidth=px(customWidth>0 ? 28 : 44);
 if(leftCellWidth>maxLeftCell||leftCellWidth<minCellWidth||
    (hasRight&&rightCellWidth<minCellWidth))return l;
 const int verticalRoom=clientH-top-px(18)-2*pad;
 const int rh=customHeight>0?px(customHeight)+gap:verticalRoom/static_cast<int>(SplitRows);
 if(rh<px(customHeight>0?28:40))return l;
 const size_t leftPages=std::min(pages,SplitRows*SplitLeftColumns),rightPages=pages-leftPages;
 l.left={0,top,3*leftCellWidth+2*gap+2*pad,static_cast<int>((leftPages+2)/3)*rh+2*pad};
 if(rightPages)l.right={rightX,top,5*rightCellWidth+4*gap+2*pad,static_cast<int>((rightPages+4)/5)*rh+2*pad};
 if(l.left.width>leftLimit||l.left.y+l.left.height>clientH||(rightPages&&(l.right.x<storageRight||l.right.x+l.right.width>clientW||l.right.y+l.right.height>clientH)))return {};
 for(size_t page=0;page<pages;++page){
  const bool right=page>=leftPages;
  const size_t local=right?page-leftPages:page;
  const size_t columns=right?SplitRightColumns:SplitLeftColumns;
  const auto& box=right?l.right:l.left;
  const int width=right?rightCellWidth:leftCellWidth;
  l.cells[l.cellCount++]={box.x+pad+static_cast<int>(local%columns)*(width+gap),
                         top+pad+static_cast<int>(local/columns)*rh,width,rh-gap,page};
 }
 l.valid=true;l.cellWidth=leftCellWidth;l.rowHeight=rh;return l;
}

// ---------------------------------------------------------------------------
// 0.4 declarative rail engine
//
// Every value the player writes is honoured verbatim. Nothing is shrunk to fit:
// if the numbers put the rail past the edge of the window, that direction grows
// a scrollbar instead of the rail silently changing size. Only an `auto` slot
// (represented as 0) is derived, and each one has exactly one derivation:
//
//   columns  auto -> as many as the available width holds at a default cell
//   rows     auto -> as many as the available height holds at a default row
//   width    auto -> available width split by the column count
//   height   auto -> available height split by the row count
//
// Placement:
//   absolute      -> originX/originY is the top-left corner of the first cell
//   anchorRightEdge -> the box's right edge is pinned to anchorX (left rail)
//   otherwise     -> the box's left edge is pinned to anchorX (right rail)
// A written origin that lands outside the window is reset to (0,0).
// ---------------------------------------------------------------------------
inline constexpr int MaxRailRows    = 64;
inline constexpr int MaxRailColumns = 64;
inline constexpr int MaxRailCells   = 2048;

struct RailRequest {
    int    columns    = 0;    // 0 = auto
    int    rows       = 0;    // 0 = auto
    int    cellWidth  = 0;    // game units, 0 = auto
    int    cellHeight = 0;    // game units, 0 = auto
    bool   absolute   = false;
    int    originX    = 0;
    int    originY    = 0;
    bool   anchorRightEdge = false;
    int    anchorX    = 0;
    int    anchorY    = 0;
    int    availW     = 0;    // space the auto sizing may use
    int    availH     = 0;
    int    clientW    = 0;
    int    clientH    = 0;
    size_t pages      = 0;    // pages this rail owns
    size_t scrollRow  = 0;
    size_t scrollCol  = 0;
    bool exactOrigin  = false;
};

struct Rail {
    bool valid{};
    int  x{}, y{}, width{}, height{};
    int  padding{}, gap{}, rowHeight{}, cellWidth{}, scrollWidth{};
    // Leftover pixels after the integer row height, spread one pixel at a time
    // over the rows so the rail lands exactly on its bottom bound.
    int  rowRemainder{};
    int  columns{}, rows{};
    std::size_t totalRows{}, visibleRows{}, scrollRow{};
    std::size_t visibleColumns{}, scrollCol{};
    bool scrollbar{}, scrollbarH{};
    int  windowTop{}, windowLeft{};

    [[nodiscard]] int CellX(int column) const noexcept {
        return x + padding + (column - static_cast<int>(scrollCol)) * (cellWidth + gap);
    }
    [[nodiscard]] int CellY(std::size_t row) const noexcept {
        const auto r = static_cast<int>(row) - static_cast<int>(scrollRow);
        const auto n = static_cast<int>(visibleRows > 0 ? visibleRows : 1);
        return y + padding + r * rowHeight + (rowRemainder > 0 ? (r * rowRemainder) / n : 0);
    }
    // Top of the row band plus its pixel height, remainder included.
    [[nodiscard]] int TrackHeight() const noexcept {
        return static_cast<int>(visibleRows) * rowHeight + rowRemainder;
    }
    [[nodiscard]] int TrackWidth() const noexcept {
        if (visibleColumns == 0) return 0;
        return static_cast<int>(visibleColumns) * cellWidth +
               (static_cast<int>(visibleColumns) - 1) * gap;
    }
};

inline Rail PlanRail(float scale, const RailRequest& req) noexcept {
    Rail r{};
    const int clientW = req.clientW;
    const int clientH = req.clientH;
    if (!std::isfinite(scale) || scale <= 0 || clientW <= 0 || clientH <= 0 || req.pages == 0) return r;
    auto px = [&](int v) { return std::max(1, static_cast<int>(std::round(v * scale))); };

    r.padding     = px(3);
    r.gap         = px(2);
    r.scrollWidth = px(12);

    const int availW = std::max(px(24), req.availW > 0 ? req.availW : clientW);
    const int availH = std::max(px(24), req.availH > 0 ? req.availH : clientH);

    // ---- vertical -------------------------------------------------------
    const int requestedRows = std::clamp(req.rows, 0, MaxRailRows);
    const bool derivedHeight = req.cellHeight <= 0;
    int rowHeight = 0;
    int rows = requestedRows;
    if (rows > 0) {
        rowHeight = derivedHeight ? std::max(px(20), availH / rows) : px(req.cellHeight) + r.gap;
    } else {
        rowHeight = derivedHeight ? px(76) : px(req.cellHeight) + r.gap;
        rows = std::clamp(availH / std::max(1, rowHeight), 1, MaxRailRows);
    }

    // ---- horizontal -----------------------------------------------------
    int columns = std::clamp(req.columns, 0, MaxRailColumns);
    int cellWidth = 0;
    if (columns > 0) {
        cellWidth = req.cellWidth > 0
                    ? px(req.cellWidth)
                    : std::max(px(20), (availW - 2 * r.padding - (columns - 1) * r.gap) / columns);
    } else {
        cellWidth = req.cellWidth > 0 ? px(req.cellWidth) : px(80);
        columns = std::clamp((availW - 2 * r.padding + r.gap) / std::max(1, cellWidth + r.gap), 1, MaxRailColumns);
    }
    if (columns < 1 || cellWidth < px(12)) return r;

    const int totalRows = std::max(1, static_cast<int>(
        (req.pages + static_cast<std::size_t>(columns) - 1) / static_cast<std::size_t>(columns)));

    // ---- placement ------------------------------------------------------
    // A written origin outside the window is meaningless: fall back to (0,0).
    const bool originReset = req.absolute &&
        (req.originX < 0 || req.originY < 0 || req.originX >= clientW || req.originY >= clientH);
    int boxX = 0;
    int boxY = 0;
    if (req.absolute) {
        boxX = originReset ? 0 : req.originX - r.padding;
        boxY = originReset ? 0 : req.originY - r.padding;
        r.windowLeft = 0;
        r.windowTop  = 0;
    } else {
        boxY = std::max(0, req.anchorY);
        r.windowLeft = req.anchorRightEdge ? 0 : req.anchorX;
        r.windowTop  = boxY;
    }

    const int windowLeft  = r.windowLeft;
    const int windowRight = req.absolute ? clientW : (req.anchorRightEdge ? req.anchorX : clientW);

    // ---- how much of it actually fits on screen -------------------------
    const int roomH = std::max(px(12), clientH - boxY - 2 * r.padding);
    size_t visibleRows = static_cast<size_t>(std::min({rows, totalRows,
                                                       std::max(1, roomH / std::max(1, rowHeight))}));
    const bool needVBar = totalRows > static_cast<int>(visibleRows);
    const int reserveW = needVBar ? r.scrollWidth + r.gap : 0;

    const int occupiedLeft = req.exactOrigin ? std::max(0, req.originX - r.padding) : windowLeft;
    const int roomW = std::max(px(12), windowRight - occupiedLeft - 2 * r.padding - reserveW);
    size_t visibleColumns = static_cast<size_t>(std::clamp(
        roomW / std::max(1, cellWidth + r.gap), 1, columns));
    const bool needHBar = columns > static_cast<int>(visibleColumns);
    if (needHBar) {
        const int roomH2 = std::max(px(12), roomH - r.scrollWidth - r.gap);
        visibleRows = static_cast<size_t>(std::min<size_t>(
            visibleRows, static_cast<size_t>(std::max(1, roomH2 / std::max(1, rowHeight)))));
    }

    const int width  = 2 * r.padding + static_cast<int>(visibleColumns) * cellWidth +
                       (static_cast<int>(visibleColumns) - 1) * r.gap + reserveW;
    const int height = 2 * r.padding + static_cast<int>(visibleRows) * rowHeight +
                       (needHBar ? r.scrollWidth + r.gap : 0);

    if (req.absolute) {
        // boxX already carries the reset when the written origin was off screen
        if (!originReset) boxX = req.originX - r.padding;
    } else if (req.anchorRightEdge) {
        boxX = req.anchorX - width;
    } else {
        boxX = req.anchorX;
    }
    if (boxX < 0 && !req.exactOrigin) boxX = 0;

    // Spread the sub-row leftover so the last row ends exactly on the bound.
    int remainder = 0;
    if (derivedHeight && requestedRows > 0 && static_cast<int>(visibleRows) == requestedRows) {
        const int extra = availH - requestedRows * rowHeight;
        if (extra > 0) remainder = std::min(extra, requestedRows - 1);
    }

    const int maxScrollRow = std::max(0, totalRows - static_cast<int>(visibleRows));
    const int maxScrollCol = std::max(0, columns - static_cast<int>(visibleColumns));

    r.x = boxX;
    r.y = boxY;
    r.width = width;
    r.height = height;
    r.columns = columns;
    r.rows = rows;
    r.rowHeight = rowHeight;
    r.cellWidth = cellWidth;
    r.rowRemainder = remainder;
    r.totalRows = static_cast<std::size_t>(totalRows);
    r.visibleRows = visibleRows;
    r.visibleColumns = visibleColumns;
    r.scrollRow = static_cast<std::size_t>(
        std::clamp(req.scrollRow, static_cast<size_t>(0), static_cast<size_t>(maxScrollRow)));
    r.scrollCol = static_cast<std::size_t>(
        std::clamp(req.scrollCol, static_cast<size_t>(0), static_cast<size_t>(maxScrollCol)));
    r.scrollbar = needVBar;
    r.scrollbarH = needHBar;
    r.valid = r.width > 0 && r.height > 0;
    return r;
}

struct RailScroll {
    bool valid{};
    int  x{}, y{}, width{}, height{}, thumbX{}, thumbY{}, thumbWidth{}, thumbHeight{};
};

inline RailScroll ComputeRailScroll(const Rail& rail) noexcept {
    RailScroll s{};
    if (!rail.valid || !rail.scrollbar || rail.visibleRows == 0 || rail.totalRows <= rail.visibleRows) return s;
    const int trackH = rail.TrackHeight();
    if (trackH <= 0) return s;
    const int minThumb = std::max(1, static_cast<int>(std::round(28 * rail.rowHeight / 76.0)));
    int thumbH = static_cast<int>(static_cast<double>(trackH) * rail.visibleRows / rail.totalRows);
    thumbH = std::clamp(thumbH, std::min(minThumb, trackH), trackH);
    const std::size_t maxScroll = rail.totalRows - rail.visibleRows;
    const double ratio = maxScroll ? static_cast<double>(rail.scrollRow) / static_cast<double>(maxScroll) : 0.0;
    s.x = rail.x + rail.width - rail.padding - rail.scrollWidth;
    s.y = rail.y + rail.padding;
    s.width = rail.scrollWidth;
    s.height = trackH;
    s.thumbX = s.x;
    s.thumbY = s.y + static_cast<int>(static_cast<double>(trackH - thumbH) * ratio);
    s.thumbWidth = s.width;
    s.thumbHeight = thumbH;
    s.valid = true;
    return s;
}

inline RailScroll ComputeRailScrollH(const Rail& rail) noexcept {
    RailScroll s{};
    if (!rail.valid || !rail.scrollbarH || rail.visibleColumns == 0 ||
        rail.columns <= static_cast<int>(rail.visibleColumns)) return s;
    const int trackW = rail.TrackWidth();
    if (trackW <= 0) return s;
    const int minThumb = std::max(1, static_cast<int>(std::round(28 * rail.cellWidth / 80.0)));
    int thumbW = static_cast<int>(static_cast<double>(trackW) * rail.visibleColumns / rail.columns);
    thumbW = std::clamp(thumbW, std::min(minThumb, trackW), trackW);
    const int maxScroll = rail.columns - static_cast<int>(rail.visibleColumns);
    const double ratio = maxScroll ? static_cast<double>(rail.scrollCol) / static_cast<double>(maxScroll) : 0.0;
    s.x = rail.x + rail.padding;
    s.y = rail.y + rail.height - rail.padding - rail.scrollWidth;
    s.width = trackW;
    s.height = rail.scrollWidth;
    s.thumbX = s.x + static_cast<int>(static_cast<double>(trackW - thumbW) * ratio);
    s.thumbY = s.y;
    s.thumbWidth = thumbW;
    s.thumbHeight = s.height;
    s.valid = true;
    return s;
}
}
