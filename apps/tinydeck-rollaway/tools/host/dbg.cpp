#include "roll.h"
#include <stdio.h>
#include <vector>
int main(){
  RwGeo g = rw_geo(RW_DEF_GAP, RW_DEF_OFF);
  int w=240,h=135; std::vector<uint16_t> a(w*h), b(w*h);
  rw_draw(a.data(), w, 0,0,w,h,1,g,false,RwView{false},nullptr,0,false);
  float q[4]={1,0,0,0};
  RwView v = rw_view(1,g,g.bx0+17,g.by0+9,q,0);
  int x0,y0,x1,y1; rw_bounds(v,w,h,&x0,&y0,&x1,&y1);
  b=a; rw_draw(b.data()+y0*w+x0, w, x0,y0,x1,y1,1,g,false,v,nullptr,0,false);
  printf("v.show %d x %.1f y %.1f r %.1f bounds %d %d %d %d\n", v.show, v.x, v.y, v.r, x0,y0,x1,y1);
  int y=y1-2; for (int x=x0; x<x1; x+=8) printf("%d:%04x/%04x ", x, a[y*w+x], b[y*w+x]); printf("\n");
}
