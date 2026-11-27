#pragma once
#include "stash_search.h"
// Shared by the game renderer and the standalone preview. Native UI primitives
// reproduce the selected shallow iron frame without new graphics hooks.
//
// 0.4.1: two palettes. Classic is the original Chaos-Era grey iron. DarkRed is
// the NewWang awakened look: the same forged iron, but the cell is a sunken
// socket (top/left in shadow, bottom/right catching light) and the numerals are
// warm aged gold instead of bone white.
namespace StashSkin {
using StashSearch::IntRect;using StashSearch::Color4f;
struct Palette {
 Color4f Body{}, Hover{}, Selected{}, Outer{}, Top{}, Shadow{}, Inner{}, Gold{}, Worn{}, Glint{}, TopInset{};
 bool Recessed = false;   // Recessed panels shade the inner top and left bevels.
};
inline constexpr Palette Classic{
 {.045f,.047f,.048f,1.f},   // Body
 {.105f,.108f,.105f,1.f},   // Hover
 {.245f,.225f,.174f,1.f},   // Selected
 {.016f,.017f,.018f,1.f},   // Outer
 {.46f,.465f,.44f,1.f},     // Top
 {.085f,.087f,.087f,1.f},   // Shadow
 {.235f,.235f,.215f,1.f},   // Inner
 {.56f,.49f,.32f,1.f},      // Gold
 {.29f,.30f,.29f,1.f},      // Worn
 {.53f,.53f,.50f,1.f},      // Glint
 {.065f,.067f,.068f,1.f},   // TopInset
 false
};
// Darkred uses a recessed face, dim red accents, and aged gold.
inline constexpr Palette DarkRed{
 {.055f,.038f,.032f,1.f},   // Recessed panel fill in warm dark iron.
 {.105f,.070f,.055f,1.f},   // Subtle red hover tint.
 {.290f,.086f,.058f,1.f},   // Red chalcedony selection inset.
 {.012f,.010f,.009f,1.f},   // Outer
 {.300f,.255f,.205f,1.f},   // Warm brown highlight on the top lip.
 {.030f,.022f,.019f,1.f},   // Shadow
 {.235f,.175f,.130f,1.f},   // Inner aged-gold stroke.
 {.520f,.395f,.215f,1.f},   // Aged-gold accent.
 {.215f,.150f,.115f,1.f},   // Rust accent.
 {.360f,.290f,.215f,1.f},   // Glint
 {.075f,.050f,.042f,1.f},   // TopInset
 true
};
template<class Draw> inline void Paint(const IntRect& r,bool selected,bool hovered,float scale,Draw draw,const Palette& p=Classic){
 if(!r.IsValid())return;
 const int t=std::max(1,static_cast<int>(std::round(2*scale)));
 if(r.width<8*t||r.height<8*t){draw(r,selected?p.Selected:p.Body);return;}
 // The outer frame stays lit from the top left; recesses invert the inner shading.
 const Color4f& lipLight=p.Top;    const Color4f& lipDark=p.Shadow;
 const Color4f& bevelUp  = p.Recessed?p.Shadow:p.Top;   // Top and left inner bevels.
 const Color4f& bevelLow = p.Recessed?p.Top:p.Shadow;   // Bottom and right inner bevels.
 draw(r,p.Outer);draw(IntRect{r.x+t,r.y+t,r.width-2*t,r.height-2*t},selected?p.Selected:(hovered?p.Hover:p.Body));
 // Thin light upper/left edge, shaded lower/right edge: original tab bevel.
 draw(IntRect{r.x+t,r.y+t,r.width-2*t,t},selected?p.Gold:lipLight);
 draw(IntRect{r.x+t,r.y+t,t,r.height-2*t},selected?p.Gold:lipLight);
 draw(IntRect{r.x+t,r.y+r.height-2*t,r.width-2*t,t},lipDark);
 draw(IntRect{r.x+r.width-2*t,r.y+t,t,r.height-2*t},lipDark);
 const auto edge=selected?p.Gold:p.Inner;
 // Darken the inner wall before drawing its edge.
 if(p.Recessed){
  draw(IntRect{r.x+2*t,r.y+2*t,r.width-4*t,t},bevelUp);
  draw(IntRect{r.x+2*t,r.y+2*t,t,r.height-4*t},bevelUp);
  draw(IntRect{r.x+2*t,r.y+r.height-3*t,r.width-4*t,t},bevelLow);
  draw(IntRect{r.x+r.width-3*t,r.y+2*t,t,r.height-4*t},bevelLow);
 }
 draw(IntRect{r.x+2*t,r.y+2*t,r.width-4*t,t},edge);
 draw(IntRect{r.x+2*t,r.y+r.height-3*t,r.width-4*t,t},edge);
 draw(IntRect{r.x+2*t,r.y+2*t,t,r.height-4*t},edge);
 draw(IntRect{r.x+r.width-3*t,r.y+2*t,t,r.height-4*t},edge);
 if(!selected&&!hovered){
  draw(IntRect{r.x+3*t,r.y+3*t,r.width-6*t,t},p.TopInset);
  // Sparse wear in the iron edge, with a constant draw budget per cell.
  const int n=std::max(1,(r.width-8*t)/7);
  draw(IntRect{r.x+3*t,r.y+t,n,t},p.Worn);
  draw(IntRect{r.x+r.width/2,r.y+t,n,t},p.Glint);
  draw(IntRect{r.x+t,r.y+r.height/3,t,t*2},p.Worn);
  draw(IntRect{r.x+r.width-3*t,r.y+r.height/2,t,t*2},p.Glint);
 }
}
inline const Palette& For(bool darkRed){return darkRed?DarkRed:Classic;}
}
