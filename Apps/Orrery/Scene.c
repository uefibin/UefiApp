#include "Scene.h"

// Coordinates are screen right, screen down, towards the observer.
// Colors are packed GOP BLT pixels (little-endian B,G,R,0).
typedef UINT32 Color;
typedef struct { int x,y,r,fx,fy; } Body;
typedef struct { int x,y,w,h; } Rect;
typedef struct { INT16 x,y,z; UINT16 u,v; } Normal;
typedef struct { int radius; Normal *pixels; } Sphere;

static int W,H,CX,CY,S;
static Color *sky, *base, *frame;
static Sphere spheres[7];
static Color maps[5][256][512];
static UINT8 cities[256][512], clouds[256][512], field[256][256];
static UINT32 seed = 123456789;
static Rect previous[8];
static int oldCount;
static const Color ice=0x70e8f4, white=0xe6f5ff, grey=0x91a8c2;
static const char *names[]={"SOL","MARS","EARTH","SATURN","NEPTUNE","LUNA"};
static const int radii[]={74,23,41,55,34,10};
static const int orbits[]={0,202,325,460,557};
static const double phase[]={0,5.65,2.38,0.32,3.72};
static const double rate[]={0,0.19,0.108,0.052,0.032};
static const int spin[]={4,17,21,39,33,0};

static int clamp(int x,int a,int b) { return x<a?a:x>b?b:x; }
static Color rgb(int r,int g,int b) {
  return (clamp(r,0,255)<<16)|(clamp(g,0,255)<<8)|clamp(b,0,255);
}
static Color mix(Color a,Color b,int t) {
  UINT32 k=clamp(t,0,256);
  return ((((a&0xff00ff)*(256-k)+(b&0xff00ff)*k)>>8)&0xff00ff)
       | ((((a&0xff00)*(256-k)+(b&0xff00)*k)>>8)&0xff00);
}
static Color add(Color a,Color b) {
  return rgb((a>>16)+(b>>16),((a>>8)&255)+((b>>8)&255),(a&255)+(b&255));
}
static UINT32 random32(void) {
  seed ^= seed<<13; seed ^= seed>>17; seed ^= seed<<5; return seed;
}
static double root(double a) { return __builtin_sqrt(a); }
#define PI 3.141592653589793
static double sine(double a) {
  a -= (int)(a/(2*PI))*2*PI;
  if (a>PI) a-=2*PI;
  if (a<-PI) a+=2*PI;
  if (a>PI/2) a=PI-a;
  if (a<-PI/2) a=-PI-a;
  double t=a*a;
  return a*(1-t*(1.0/6-t*(1.0/120-t*(1.0/5040-t*(1.0/362880-t/39916800)))));
}
// Longitude in half-turns, for precomputing the front hemisphere.
static double angle(double x,double z) {
  double a=ABS(x), t=MAX(a,z)>0?MIN(a,z)/MAX(a,z):0;
  double q=t*(PI/4+0.273*(1-t));
  if (a>z) q=PI/2-q;
  return (x<0?-q:q)/PI;
}
// Periodic lattice, 8 fractional bits. All map octaves wrap at longitude zero.
static int noise(int x,int y,int mask) {
  int i=(x>>8)&mask, j=(y>>8)&255, u=x&255, v=y&255;
  int k=(i+1)&mask, l=(j+1)&255;
  u=(u*u*(768-2*u))>>16; v=(v*v*(768-2*v))>>16;
  int a=field[j][i]*(256-u)+field[j][k]*u;
  int b=field[l][i]*(256-u)+field[l][k]*u;
  return ((a*(256-v)+b*v)>>16)-128;
}
static int terrain(int x,int y) {
  return noise(x,y,7)+noise(x*2,y*2,15)/2+noise(x*4,y*4,31)/4
       +noise(x*8,y*8,63)/8+noise(x*16,y*16,127)/16+noise(x*32,y*32,255)/32;
}
static void textures(void) {
  for(int y=0;y<256;y++) for(int x=0;x<256;x++) field[y][x]=(UINT8)random32();
  for(int y=0;y<256;y++) for(int x=0;x<512;x++) {
    int grain=noise(x*128,y*128,255);
    int warp=terrain(x*4,y*5+8700);
    int n=terrain(x*4+warp,y*5+warp/2);
    int lat=ABS(y-128);
    // Ocean, shallows, vegetation, dry highlands, polar caps.
    Color land=mix(0x388068,0xc7aa69,2*n+lat-30);
    land=mix(land,0xf6f0df,(n-104)*6);
    Color sea=mix(0x06358b,0x17baca,6*(n+33));
    Color earth=n>12?land:sea;
    earth=mix(earth,0xe3fcff,(lat-97)*16+n*2);
    maps[2][y][x]=earth;
    // Sparse clusters on temperate coastal lowlands.
    if(n>12 && n<52 && lat<85 && warp>0 && grain>37)
      cities[y][x]=(UINT8)clamp((grain-37)*4,0,254);
    int f=terrain(x*4+warp*2,y*7+3200+n);
    clouds[y][x]=(UINT8)clamp((f-8)*3+grain/3,0,239);
    maps[1][y][x]=mix(mix(0x762c22,0xffac6a,n+119+grain/4),0xffefe4,(lat-109)*24+warp);
    int bands=noise(x*4,y*34+warp/2,7)+noise(0,y*145,7)/2;
    maps[3][y][x]=mix(0xad6e44,0xffefd0,164+bands/2+grain/10-lat/2);
    maps[4][y][x]=mix(0x3035ac,0x52eeff,122+bands/2+warp/3-lat/2);
    int flare=terrain(x*4+n,y*8+18000);
    maps[0][y][x]=clamp(147+flare/2+grain/2,0,255);
  }
}
// One reusable premultiplied BGRA layer, with a transparent one-pixel border.
// S<=1200 bounds the largest moving sprite (Saturn) to 305 x 157.
static Color layer[320*180];
static int left,top;
static BOOLEAN layering;
static Color lerp4(Color a,Color b,UINT32 t) {
  UINT32 rb=(a&0xff00ff)*(256-t)+(b&0xff00ff)*t;
  UINT32 ga=((a>>8)&0xff00ff)*(256-t)+((b>>8)&0xff00ff)*t;
  return (((rb+0x800080)>>8)&0xff00ff)|((ga+0x800080)&0xff00ff00);
}
static void composite(Body b,int w,int h) {
  for(int y=1;y<=h+1;y++) for(int x=1;x<=w+1;x++) {
    Color *p=layer+y*320+x;
    if(!(p[0]|p[-1]|p[-320]|p[-321])) continue;
    Color c=lerp4(lerp4(p[0],p[-1],b.fx),lerp4(p[-320],p[-321],b.fx),b.fy);
    Color *dest=frame+(top+y)*W+left+x;
    int alpha=c>>24;
    *dest=alpha==255?(c&0xffffff):add(c&0xffffff,mix(*dest,0,alpha));
  }
}
static void point(int x,int y,Color c,int alpha) {
  if(layering) {
    Color *p=layer+(y-top)*320+x-left;
    *p=lerp4(*p,c|0xff000000u,clamp(alpha,0,256));
    return;
  }
  if((unsigned)x<(unsigned)W && (unsigned)y<(unsigned)H)
    frame[y*W+x]=mix(frame[y*W+x],c,alpha);
}
static void heavens(void) {
  // Low-frequency nebula sampled in four-pixel cells.
  for(int y=0;y<H+4;y+=4) for(int x=0;x<W+4;x+=4) {
    int u=x*960/S,v=y*960/S;
    int w=terrain(u+431,v+7000);
    int n=terrain(u*2+w,v*2+2900+w);
    int d=ABS((y-CY)*700/S+(x-CX)*345/S+w/2);
    int fog=clamp(220-d,0,220)*(130+n)/256;
    int violet=clamp(150+(x-CX)*250/S+w,0,256);
    Color tint=mix(0x146284,0x784496,violet);
    Color c=add(0x030713,mix(0,tint,clamp(fog,0,235)*clamp(fog,0,235)/290));
    if(x<W && y<H) sky[y*W+x]=c;
  }
  for(int y=0;y<H;y++) for(int x=0;x<W;x++) {
    int i=x&~3,j=y&~3,k=MIN(i+4,(W-1)&~3),l=MIN(j+4,(H-1)&~3);
    int t=(x&3)*64;
    sky[y*W+x]=mix(mix(sky[j*W+i],sky[j*W+k],t),mix(sky[l*W+i],sky[l*W+k],t),(y&3)*64);
  }
  for(int i=0;i<W*H/145;i++) {
    int x=random32()%W,y=random32()%H;
    int bright=random32()%200;
    Color c=(random32()%6==0)?0xffcda4:0xb2daff;
    sky[y*W+x]=add(sky[y*W+x],mix(0,c,bright*bright/215+12));
    if(i%68) continue;
    int r=i%5?4:10;
    for(int j=-r;j<=r;j++) for(int k=-r;k<=r;k++) {
      if((unsigned)(x+k)>=(unsigned)W || (unsigned)(y+j)>=(unsigned)H) continue;
      int a=260/(1+j*j+k*k);
      if((j==0||k==0)&&r==10) a+=100/(1+ABS(j+k));
      Color *p=&sky[(y+j)*W+x+k];
      *p=add(*p,mix(0,c,a));
    }
  }
}

static int scale(int n) { return n*S/1000; }
// Signed 24.8 orbital coordinates. Shear before rounding, including the moon.
static void path(int a,double t,int *x,int *y) {
  double dx=a*sine(t+PI/2);
  *x=(int)(256*dx);
  *y=(int)(256*(a*0.445*sine(t)-dx/6));
}
static Body place(int x,int y,int r) {
  return (Body){CX+(x>>8),CY+(y>>8),r,x&255,y&255};
}
static void backdrop(BOOLEAN paths) {
  CopyMem(base,sky,W*H*sizeof(Color));
  frame=base;
  if(paths) for(int i=1;i<=4;i++) {
    int a=scale(orbits[i]);
    for(int j=0;j<a*12;j++){
      double t=2*PI*j/(a*12);
      double fx=CX+a*sine(t+PI/2), fy=CY+a*0.445*sine(t)-(fx-CX)/6;
      int x=(int)fx,y=(int)fy;
      int u=(int)((fx-x)*32),v=(int)((fy-y)*32);
      int weight=12+(int)(15*ABS(sine(t)));
      for(int q=0;q<2;q++) for(int k=0;k<2;k++)
        point(x+q,y+k,0x91b5d6,weight*(q?u:32-u)*(k?v:32-v)/1024);
    }
  }
  // Static coronal streamers, warm bloom and a narrow horizontal flare.
  int r=scale(radii[0]), limit=MIN(6*r,MIN(CX,CY));
  for(int y=-limit;y<limit;y++) for(int x=-6*r;x<6*r;x++) {
    double d=root(x*x+y*y)/r;
    if(d<0.97 || d>5.9) continue;
    double gap=MAX(0.0,d-1.0);
    int a=(int)(x*90/d), b=(int)(y*90/d);
    int ray=noise(a,b,255)+noise(3*a,3*b,255)/2;
    double glow=(1-d/6)*(1-d/6);
    double intensity=glow*((220+ray)/(1+gap*8)+115/(1+gap*gap*7)+45.0/(1+ABS(y)));
    Color *p=&base[(CY+y)*W+CX+x];
    *p=add(*p,rgb((int)(1.6*intensity),(int)(0.65*intensity),(int)(0.13*intensity)));
  }
}
static BOOLEAN mesh(Sphere *s,int r) {
  s->radius=r;
  s->pixels=AllocateZeroPool((2*r+1)*(2*r+1)*sizeof(Normal));
  if(!s->pixels) return FALSE;
  Normal *p=s->pixels;
  for(int y=-r;y<=r;y++) for(int x=-r;x<=r;x++,p++) {
    int z2=r*r-x*x-y*y;
    if(z2<0) { p->z=-1; continue; }
    double z=root(z2);
    p->x=x*256/r;p->y=y*256/r;p->z=(INT16)(z*256/r);
    // Tilt the spin axis in the image plane, matching the projected rings.
    double u=0.948683298*x-0.316227766*y;
    double v=0.316227766*x+0.948683298*y;
    p->u=(UINT16)(256+256*angle(u,z));
    p->v=(UINT16)clamp((int)(128+256*angle(v,root(u*u+z*z))),0,255);
  }
  return TRUE;
}
static void rings(Body b,BOOLEAN front,int lx,int ly,int lz) {
  int r=b.r, extent=r*23/10;
  for(int y=-r;y<=r;y++) for(int x=-extent;x<=extent;x++) {
    int v=x+3*y;
    if((v>=0)!=front) continue;
    // Inverse projection of a tilted circular disk.
    int u=3*x-y;
    int d2=u*u+v*v*10;
    if(d2<16*r*r || d2>50*r*r) continue;
    int a=(int)(root(d2*0.1)*256/r);
    // Band-limit ring structure to avoid moire on the narrow axis.
    int stripe=noise(0,a*25,7)/5;
    if(r>100) stripe+=noise(0,a*63,7)/9;
    int alpha= a<368 ? 80 : a<488 ? 205 : a<503 ? 26 : a<558 ? 150 : 50;
    Color c=mix(0x9e7963,0xffebbd,138+stripe*2);
    // Test the ray from the ring plane towards the sun against the globe.
    int along=(x*lx+y*ly+(v*243/256)*lz)/256;
    if(along<0) {
      int clearance=d2/10-along*along-r*r;
      int shade=clamp(152+clearance*800/(r*r),45,256);
      c=mix(0x070d24,c,shade);
    }
    point(b.x+x,b.y+y,c,alpha+stripe);
  }
}
static void paint(int id, Body b, Sphere *s, double time, BOOLEAN focus, int eclipse) {
  int r=b.r;
  double dx=focus?-0.8:CX-b.x-b.fx/256.0, dy=focus?-0.4:CY-b.y-b.fy/256.0;
  double dz=focus?0.42:scale(65)+(b.x-CX)/8.0;
  double len=root(dx*dx+dy*dy+dz*dz);
  int lx=(int)(256*dx/len), ly=(int)(256*dy/len), lz=(int)(256*dz/len);
  if(id==3) rings(b,FALSE,lx,ly,lz);
  int planeLight=lx+3*ly-lz*270/256;
  double rotation=time*spin[id], wind=time*26;
  int shift=(int)rotation, drift=(int)wind;
  int frac=(int)((rotation-shift)*256), cloudFrac=(int)((wind-drift)*256);
  Normal *p=s->pixels;
  for(int y=-r;y<=r;y++) for(int x=-r;x<=r;x++,p++) {
    if(p->z<0) continue;
    int u=(p->u+shift)&511, v=p->v, z=p->z;
    Color c;
    if(id==0) {
      int f=mix(maps[0][v][u],maps[0][v][(u+1)&511],frac)
          +maps[0][(v+(int)(time*5))&255][(u-shift*2)&511]/2;
      int t=f+z/3;
      c=rgb(255,63+t/2,t-182);
    } else {
      int dot=(p->x*lx+p->y*ly+z*lz)>>8;
      int light=clamp(24+dot*2,0,256);
      int amount=22+light/2+MAX(dot,0)/2;
      int rim=(256-z)*(256-z)/256;
      if(id==5) c=0xc4bcb8;
      else c=mix(maps[id][v][u],maps[id][v][(u+1)&511],frac);
      if(id==2) {
        int cu=(p->u+drift)&511;
        int cloud=mix(clouds[v][cu],clouds[v][(cu+1)&511],cloudFrac);
        c=mix(c,0xf0fbff,cloud);
        int glint=clamp((dot+z-345)*2,0,155);
        if((c&255)>(c>>16)+60) c=mix(c,0xfffafa,glint);
      }
      if(id==3 && planeLight && dot>0) {
        // Intersect the surface-to-sun ray with the same ring plane.
        int t=-(p->x+3*p->y-z*270/256)*256/planeLight;
        if(t>0 && t<580) {
          int d2=65536+t*t+2*t*dot;
          if(d2>346*346 && d2<558*558)
            amount=amount*(d2<488*488?154:209)/256;
        }
      }
      c=mix(0x04081a,c,amount*eclipse/256);
      if(id==2 && dot<0) {
        int lum=mix(cities[v][u],cities[v][(u+1)&511],frac);
        c=add(c,mix(0,0xffbc5a,lum*MIN(-dot*3,256)/256));
      }
      if(id!=5) {
        Color air=id==1?0xff9359:id==3?0xffdca5:0x53caff;
        c=add(c,mix(0,air,rim*(light+60)/300));
      }
    }
    if(layering) layer[(b.y+y-top)*320+b.x+x-left]=c|0xff000000u;
    else frame[(b.y+y)*W+b.x+x]=c;
  }
  if(id==3) rings(b,TRUE,lx,ly,lz);
}

BOOLEAN InitScene(int width,int height) {
  W=width; H=height; CX=W/2; CY=H/2;
  S=MIN(1200,MIN(W*1000/1280,H*1000/720));
  sky=AllocatePool(W*H*4); base=AllocatePool(W*H*4); frame=AllocatePool(W*H*4);
  if(!sky || !base || !frame) return FALSE;
  for(int i=0;i<7;i++) if(!mesh(spheres+i,scale(i==6?193:radii[i]))) return FALSE;
  textures();
  heavens();
  Color *saved=frame;
  backdrop(TRUE);
  frame=saved;
  return TRUE;
}
void FreeScene(void) {
  if(sky) FreePool(sky);
  if(base) FreePool(base);
  if(frame) FreePool(frame);
  for(int i=0;i<7;i++) if(spheres[i].pixels) FreePool(spheres[i].pixels);
}

// Five columns per glyph, low bit at top.
static const UINT8 glyphs[][5]={
 {126,9,9,9,126},{127,73,73,73,54},{62,65,65,65,34},{127,65,65,34,28},
 {127,73,73,73,65},{127,9,9,9,1},{62,65,73,73,122},{127,8,8,8,127},
 {0,65,127,65,0},{32,64,65,63,1},{127,8,20,34,65},{127,64,64,64,64},
 {127,2,12,2,127},{127,4,8,16,127},{62,65,65,65,62},{127,9,9,9,6},
 {62,65,81,33,94},{127,9,25,41,70},{38,73,73,73,50},{1,1,127,1,1},
 {63,64,64,64,63},{31,32,64,32,31},{127,32,24,32,127},{99,20,8,20,99},
 {3,4,120,4,3},{97,81,73,69,67},
 {62,81,73,69,62},{0,66,127,64,0},{98,81,73,73,70},{34,65,73,73,54},
 {24,20,18,127,16},{39,69,69,69,57},{62,73,73,73,50},{1,113,9,5,3},
 {54,73,73,73,54},{38,73,73,73,62},{64,48,8,6,1},{8,8,8,8,8},
 {8,8,62,8,8},{0,0,96,0,0}
};
static void text(int x,int y,int size,Color c,const char *str) {
  for(;*str;str++,x+=7*size) {
    int a=*str;
    int g=a>='A'&&a<='Z'?a-'A':a>='0'&&a<='9'?a-'0'+26:
          a=='/'?36:a=='-'?37:a=='+'?38:a=='.'?39:-1;
    if(g<0) continue;
    for(int i=0;i<5*size;i++) for(int j=0;j<7*size;j++)
      if(glyphs[g][i/size]&(1<<(j/size))) point(x+i,y+j,c,256);
  }
}
static void number(int x,int y,int n,int size) {
  char digits[]={(char)('0'+n/10),(char)('0'+n%10),0};
  text(x,y,size,white,digits);
}
static void hud(Controls c) {
  int m=scale(37), a=W>=960?2:1;
  text(m,m,a,white,"O R R E R Y");
  text(m,m+10*a+3,1,ice,"UEFI   /   V4.1");
  text(W-m-6*7*a,m,a,grey,"   FPS");
  if(c.pause) text(W-m-42,m+10*a+3,1,ice,"PAUSED");
  else {
    number(W-m-21,m+10*a+3,c.speed,1);
    text(W-m-7,m+10*a+3,1,ice,"X");
  }
  int y=H-m-7;
  text(m,y,1,ice,"TAB"); text(m+30,y,1,white,"VIEW");
  text(m+82,y,1,ice,"SPACE");text(m+126,y,1,white,"PAUSE");
  text(m+184,y,1,ice,"+/-");text(m+215,y,1,white,"SPEED");
  text(m+272,y,1,ice,"O");text(m+288,y,1,white,"ORBITS");
  text(m+352,y,1,ice,"H");text(m+368,y,1,white,"HUD");
  text(W-m-56,y,1,ice,"ESC");text(W-m-28,y,1,white,"EXIT");
  if(c.view) {
    text(m,H/2-35,1,ice,"BODY /");
    number(m+49,H/2-35,c.view,1);
    text(m,H/2-12,a+1,white,names[c.view]);
    text(m,H/2+25,1,grey,"0  SYSTEM");
  }
}
static Rect box(int x,int y,int w,int h) {
  int left=MAX(x,0), top=MAX(y,0);
  return (Rect){left,top,MIN(x+w,W)-left,MIN(y+h,H)-top};
}
static void restore(Rect b, Color *src) {
  for(int j=b.y;j<b.y+b.h;j++) {
    int offset=j*W+b.x;
    CopyMem(frame+offset,src+offset,b.w*4);
  }
}
static Rect join(Rect a,Rect b) {
  int x=MIN(a.x,b.x), y=MIN(a.y,b.y);
  return box(x,y,MAX(a.x+a.w,b.x+b.w)-x,MAX(a.y+a.h,b.y+b.h)-y);
}
// Approximate penumbra from the apparent disks in the orbital plane.
static int sunlight(int i, double t) {
  int illumination=256;
  for(int j=1;j<i;j++) {
    double delta=phase[j]-phase[i]+(rate[j]-rate[i])*t;
    if(sine(delta+PI/2)<=0) continue;
    double d=ABS(sine(delta))*orbits[j];
    double sun=74.0*(orbits[i]-orbits[j])/orbits[i];
    if(d<sun+radii[j]) {
      double cover=MIN(1.0,(sun+radii[j]-d)/(2*sun));
      illumination-= (int)(175*cover*MIN(1.0,radii[j]/sun));
    }
  }
  return MAX(illumination,58);
}
EFI_STATUS Render(EFI_GRAPHICS_OUTPUT_PROTOCOL *g, Controls c, BOOLEAN reset) {
  static BOOLEAN paths=TRUE;
  Rect current[8];
  int count=0;
  if(!c.view && paths!=c.paths) {
    Color *saved=frame;
    backdrop(c.paths);
    frame=saved;
    paths=c.paths;
  }
  Color *src=c.view?sky:base;
  if(reset) CopyMem(frame,src,W*H*4);
  else for(int i=0;i<oldCount;i++) restore(previous[i],src);
  Body b[6];
  int order[]={0,1,2,3,4,5};
  int depth[6]={0};
  for(int i=0;i<=4;i++) {
    int x,y;
    path(scale(orbits[i]),phase[i]+rate[i]*c.time,&x,&y);
    b[i]=place(x,y,scale(radii[i]));
    depth[i]=y+x/6;
  }
  int mx,my;
  path(scale(76),c.time*0.61+0.6,&mx,&my);
  b[5]=place((b[2].x-CX)*256+b[2].fx+mx,(b[2].y-CY)*256+b[2].fy+my,scale(10));
  depth[5]=depth[2]+my+mx/6;
  for(int i=1;i<6;i++) for(int j=i;j>0 && depth[order[j]]<depth[order[j-1]];j--) {
    int tmp=order[j]; order[j]=order[j-1]; order[j-1]=tmp;
  }
  if(c.view) {
    int r=spheres[6].radius;
    Body big={CX,CY,r,0,0};
    paint(c.view,big,spheres+6,c.time,TRUE,256);
    int w=c.view==3?r*23/10:r;
    current[count++]=box(CX-w,CY-r,2*w+1,2*r+1);
  } else {
    for(int j=0;j<6;j++) {
      int i=order[j];
      int r=b[i].r, w=i==3?r*23/10:r;
      int x=b[i].x,y=b[i].y;
      BOOLEAN label=c.hud && i>0 && i<5;
      if(label) w=MAX(w,30);
      int width=2*w+1,height=2*r+(label?22:1);
      if(i) {
        left=x-w-1; top=y-r-1;
        layering=TRUE;
        ZeroMem(layer,(height+2)*320*sizeof(Color));
      }
      paint(i,b[i],spheres+i,c.time,FALSE,i>0&&i<5?sunlight(i,c.time):256);
      if(label) {
        text(x-25,y+r+14,1,0x01040a,names[i]);
        text(x-26,y+r+13,1,white,names[i]);
      }
      if(i) {
        layering=FALSE;
        composite(b[i],width,height);
      }
      current[i]=box(x-w,y-r,width+1,height+1);
      ++count;
    }
  }
  if(c.hud) {
    hud(c);
    int a=W>=960?2:1,m=scale(37);
    if(c.fps) number(W-m-42*a,m,MIN(c.fps,99),a);
    else text(W-m-42*a,m,a,grey,"--");
    current[count++]=box(W-m-42*a,m,14*a,7*a);
  }
  for(int i=0;i<count;i++) {
    Rect b=reset?box(0,0,W,H):join(previous[i],current[i]);
    EFI_STATUS status=g->Blt(g,(EFI_GRAPHICS_OUTPUT_BLT_PIXEL*)frame,
      EfiBltBufferToVideo,b.x,b.y,b.x,b.y,b.w,b.h,W*4);
    if(EFI_ERROR(status)) return status;
    if(reset) break;
  }
  CopyMem(previous,current,count*sizeof(Rect));
  oldCount=count;
  return EFI_SUCCESS;
}

