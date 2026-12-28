#pragma once

// FreeInk SDK: outline decoder and scanline rasterizer (FreeInkType).
//
// Draws compressed quadratic outlines straight from flash into packed 2-bit
// pixels. Nothing is allocated and nothing is decompressed to RAM first: the
// contour data is decoded while each band of rows is scanned.
//
// Contour data is one header (twice the point count, plus one if every point is
// a control point) followed by edges. An edge is relative to the direction of the
// previous one and takes one to five bytes. A run of edges can be copied from an
// earlier contour. tools/inktype_font.py writes this format and reads tileModel
// from this file, so change them together.
//
// Use FreeInkType.h unless you are writing another adapter.

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <type_traits>

namespace freeink {
namespace inktype {
constexpr int SAMPLES = 4;         // Scan lines per pixel row
constexpr int BAND = 12;           // Rows drawn at a time by the usual workspace
constexpr int MAX_HITS = 24;       // Edge crossings one scan line can hold
constexpr int CONTOUR_WIDTH = 109; // Widest glyph or tile, in pixels

// Working memory for drawing. BandWorkspace<12> takes about 1.9 KB. BandWorkspace<1> is smaller and slower.
template<int Rows> struct BandWorkspace {
  static constexpr int capacity=Rows==1 ? MAX_HITS : 16*Rows;
  static constexpr int maxRows=Rows==1 ? 1 : capacity/8;
  uint16_t hits[capacity*SAMPLES];
  uint8_t count[maxRows*SAMPLES];
  uint16_t ink[CONTOUR_WIDTH];
};

constexpr int UNIT = 128;           // Subpixels per pixel
constexpr int STEP = UNIT / SAMPLES;

struct Point {
  int x, y;
};

inline Point middle(Point a, Point b) { return {(a.x+b.x+1)/2, (a.y+b.y+1)/2}; }

inline constexpr uint8_t tileModel[]={13,0,0,0,1,22,0,0,0,0,22,0,0,0,1,23,0,0,0,0,20,0,0,0,0,30,0,0,0,1,29,0,
0,0,0,0,0,43,0,1,29,0,0,0,1,32,0,0,0,1,32,0,0,0,0,21,0,0,0,0,31,0,0,0,
0,27,0,0,0,0,30,0,0,0,0,0,0,55,0,1,28,0,0,0,0,24,0,0,0,0,33,0,0,0,0,26,
0,0,0,0,25,0,0,0,0,14,0,0,0,1,19,0,0,0,0,12,0,0,0,1,4,0,0,0,1,31,0,0,
0,1,14,0,0,0,0,0,0,213,255,1,0,0,201,255,1,0,0,13,0,1,33,0,0,0,1,23,0,0,0,1,
35,0,0,0,0,18,0,0,0,0,36,0,0,0,0,17,0,0,0,0,21,0,0,0,1,24,0,0,0,1,20,0,
0,0,1,34,0,0,0,0,28,0,0,0,1,27,0,0,0,1,44,0,0,0,0,38,0,0,0,0,19,0,0,0,
1,15,0,0,0,1,39,0,0,0,0,25,0,0,0,1,34,0,0,0,1,35,0,0,0,1,16,0,0,0,1,0,
0,54,0,1,18,0,0,0,1,26,0,0,0,1,3,0,0,0,1,15,0,0,0,0,37,0,0,0,0,40,0,0,
0,0,11,0,0,0,1,36,0,0,0,1,37,0,0,0,1,16,0,0,0,0,45,0,0,0,0,42,0,0,0,0,
41,0,0,0,0,5,0,0,0,1,17,0,0,0,1,38,0,0,0,1,8,0,0,0,1,39,0,0,0,1,0,0,
12,0,1,43,0,0,0,0,47,0,0,0,0,46,0,0,0,0,0,0,4,0,1,13,0,0,0,0,40,0,0,0,
1,55,0,0,0,0,50,0,0,0,0,44,0,0,0,1,49,0,0,0,0,42,0,0,0,1,10,0,0,0,1,46,
0,0,0,1,48,0,0,0,0,43,0,0,0,1,49,0,0,0,1,41,0,0,0,1,51,0,0,0,0,45,0,0,
0,1,53,0,0,0,0,54,0,0,0,0,47,0,0,0,1,58,0,0,0,0,62,0,0,0,0,52,0,0,0,0,
50,0,0,0,1,0,0,44,0,1,0,0,88,0,1,0,0,42,0,1,6,0,0,0,1,0,0,89,0,1,53,0,
0,0,1,12,0,0,0,0,52,0,0,0,1,54,0,0,0,1,60,0,0,0,0,0,0,202,255,1,0,0,27,0,
1,55,0,0,0,1,0,0,28,0,1,48,0,0,0,1,56,0,0,0,1,59,0,0,0,0,0,0,32,0,1,9,
0,0,0,1,0,0,3,0,255,3,0,0,5,0,0,4,1,0,0,1,1,0,1,0,1,2,0,0,2,2,0,2,
1,0,1,2,0,3,1,0,255,0,4,0,2,3,0,0,0,0,1,3,0,1,0,0,0,1,3,2,0,2,3,0,
1,254,0,2,0,1,3,0,0,4,1,0,2,4,0,1,255,0,0,254,3,2,254,0,3,3,0,0,2,0,0,253,
3,1,3,0,4,2,0,5,1,0,1,1,1,2,255,0,2,253,0,4,0,0,5,2,0,2,1,1,0,254,0,1,
0,5,4,3,0,0,0,2,3,253,0,2,5,0,0,255,0,0,1,1,3,4,0,1,253,0,255,0,0,3,0,1,
6,1,0,0,255,2,255,252,1,3,254,0,4,4,0,255,3,1,6,2,0,255,1,0,2,0,5,3,5,0,0,2,
1,255,2,1,0,253,0,5,3,0,255,253,1,4,253,0,3,252,0,0,3,1,3,255,0,1,4,0,4,254,0,3,
1,1,3,6,0,4,0,1,3,7,0,2,6,0,1,2,1,5,254,0,7,2,0,4,252,0,5,0,0,9,45,1,
5,253,0,7,1,0,6,3,0,4,5,0,5,4,0,254,0,0,0,3,3,2,252,0,255,251,1,4,6,0,5,5,
0,5,252,0,6,4,0,255,0,5,0,255,1,255,255,0,7,3,0,7,4,0,0,3,0,254,1,0,6,252,0,6,
254,0,4,7,0};
inline constexpr uint32_t steps[]={2147990544,2147990800,2148025104,2148025360,2147991312,2147991056,2148024592,2143814160,2148024848,2147991824,2147990032,2148024336,2148025872,2147991568,2147990288,2147992080,2148024080,2148023824,2148023312,2148025616,2142765584,2144862736,2143814416,2147992592,2141717008,2148023056,2235039760,2139619600,2143813904,2144862480,2146959632,2140668688,2148023568,2140668432,2147992848,2145911056,2147992336,2142765840,2225602576,2145910288,2224554000,2141717264,2146959888,2148008464,2159539712,2140668176,2142765328,2223505424,2146958864,2146959376,2221408272,2222456848,2148022544,2148026128,2145910544,2220359696,2148022800,2145910800,2147993104,2147989776,2146959120,2159540480,2219311120,2147993360,2140668944,2137522176,2230845456,2148008208,2139620112,2141716752,2138571024,2146960144,2148008720,2148022288,2156393216,2144862992,2145910032,2141717520,2139619856,2218262544,2144861712,2147993872,2145911312,2144862224,2148022032,2146958608,2144861456,2147993616,2148007184,2148021776,2148008976,2143814672,2148021520,2142766096,2147989520,2148007952,1879572496,2147942424,2148007960,2139617300,2156390404,2139621396,2122840084,2139613188,2416443408,2156398596,1611137040,2148007936,2156394500,2139621380,2147876888,2684878864,1879572480,2122844164,2122844180,2148073496,2147942408,2139617284,2148139032,2156386308,2147811352,2122848260,2122831876,2139625476,2156402692,2122840068,1342701584,2139609092,2122835972,2122852356,2139629572,2106071044,2106066948,2156398612,2173179908,2173167620,2173175812,2156406788,2106054660,2106058756,2148007944,2122827780,2106062852,2173184004,2173163524,2173171716,2089285636,2173175828,2139604996,2089281540,2156394516,2106050564,2122856452,2139625492,2148204568,2139633684,2189953028,2189953044,2206730244,2189957124,2122823684,2147745816,2156382212,2072508420,2189948932,2953314320,2106066964,2156410884,2173188100,2106075140,2089293828,2206734356,2189961236,2089289748,2189965332,2139633668,2089289732,2089277444,2156378132,2106062868,2139613204,2206726148,2106046468,2206734340,2189961220,2156402708,2089293844,2072504324,2189944836,2139600900,2173179924,2189957140,2223507460,2156414980,2072512532,2206730260,2055731204,2122848276,2189944852,2173188116,2173159428,2122856468,2139629588,2122860548,2089281556,2189940740,2089273348,2173171732,2156406804,2072512516,2173155348,2173184020,2122819588,2072516628,2106071060,2055727108,2055735300,2122835988,2206722052,2223503364,2072504340,2173192196,2189932564};
struct Cursor {
  const uint8_t* pos;
  const uint8_t* end;
  bool packed;
  bool card;
  template<unsigned literals=95>
  bool residual(int& x,int& y,bool& on, const uint32_t* table=steps) {
      const unsigned id=*pos++;
      if (id<223) {
        const uint32_t code=table[id];
        unsigned rest=0;
        if (id>=literals) {
          if (pos==end) return false;
          rest=*pos++;
        }
        const unsigned shift=code&15;
        const unsigned hi=rest>>shift;
        x=int(code>>20)-2048+int(hi);
        y=int((code>>8)&4095)-2048+int(rest-(hi<<shift));
        on=(code>>4)&1;
        return true;
      }
      if (end-pos<2) return false;
      int a=pos[0]*256+pos[1], b=0;
      pos+=2;
      if (id<255) {
        a+=int(id-223)*65536;
        on=a>>20;
        b=a&1023;
        a=(a>>10)&1023;
      } else {
        if (end-pos<2) return false;
        a=pos[-2]+256*pos[-1];
        on=a&1;
        a>>=1;
        b=pos[0]+256*pos[1];
        pos+=2;
      }
      x=(a>>1)^-(a&1);
      y=(b>>1)^-(b&1);
      return true;
    }
  int prevx=0,prevy=0;
  bool predict(int& x,int& y,bool& on) {
    if (!residual(x,y,on)) return false;
    const int r=on ? 29 : 93;
    x+=(prevx*r+32)>>6;
    y+=(prevy*r+32)>>6;
    if (x < -16384 || x > 16384 || y < -16384 || y > 16384) return false;
    prevx=on ? 0 : x;
    prevy=on ? 0 : y;
    return true;
  }
  bool delta(int& x,int& y,bool& on) {
    if (pos==end) return false;
    if (packed && card) return predict(x,y,on);
    if (packed) {
      const unsigned id=*pos++;
      if (id<116) {
        const auto* p=tileModel+5*id;
        x=int16_t(p[0]+256*p[1]); y=int16_t(p[2]+256*p[3]); on=p[4];
        return true;
      }
      if (id<223) {
        if (pos==end) return false;
        const auto* p=tileModel+580+3*(id-116);
        const unsigned r=*pos++;
        const int a=int8_t(p[0]), b=int8_t(p[1]);
        on=p[2]&1;
        if (p[2]<2) {x=a*16+int(r>>4); y=b*16+int(r&15);}
        else if (p[2]<4) {x=0; y=b*256+int(r);}
        else {x=a*256+int(r); y=0;}
        return true;
      }
      if (end-pos<2) return false;
      int a=pos[0]*256+pos[1], b=0;
      pos+=2;
      if (id<255) {
        a+=int(id-223)*65536;
        on=a>>20;
        b=a&1023;
        a=(a>>10)&1023;
      } else {
        if (end-pos<2) return false;
        a=pos[-2]+256*pos[-1];
        on=a&1;
        a>>=1;
        b=pos[0]+256*pos[1];
        pos+=2;
      }
      x=(a>>1)^-(a&1);
      y=(b>>1)^-(b&1);
      return true;
    }
    const int u=read(),v=read();
    if (u<0||v<0) return false;
    x=(u>>2)^-((u>>1)&1);
    y=(v>>1)^-(v&1);
    on=u&1;
    return true;
  }
  int read() {
    if (pos == end) return -1;
    int v = *pos++;
    if (v < 128) return v;
    if (pos == end || *pos >= 128) return -1;
    return (v & 127) + *pos++ * 128;
  }
};

// Convert the outline dictionary at compile time to the same aligned layout
// as regional residuals. One load supplies both coordinates and the on-curve bit.
struct EdgeTable {
  uint32_t words[223]{};
  constexpr EdgeTable() {
    for (int i = 0; i < 223; ++i) {
      int x = 0, y = 0;
      unsigned on = 0, shift = 0;
      if (i < 116) {
        const auto* p = tileModel + 5*i;
        x = int16_t(p[0] + 256*p[1]);
        y = int16_t(p[2] + 256*p[3]);
        on = p[4];
      } else {
        const auto* p = tileModel + 580 + 3*(i-116);
        on = p[2] & 1;
        shift = p[2] < 2 ? 4 : p[2] < 4 ? 8 : 0;
        x = int8_t(p[0]) * (1 << (8-shift));
        y = int8_t(p[1]) * (1 << shift);
      }
      words[i] = (uint32_t(x+2048) << 20) | (uint32_t(y+2048) << 8) | (on << 4) | shift;
    }
  }
};
inline constexpr EdgeTable edgeTable{};

// A wide literal cannot set bit 7 of its high X byte in these embedded outlines.
// Reuse that bit for a backward distance and a count of literal edges.
struct PhraseCursor : Cursor {
  const uint8_t* begin;
  const uint8_t* resume = nullptr;
  unsigned remaining = 0;
  const uint8_t* limit = nullptr;

  bool delta(int& x, int& y, bool& on) {
    if (pos == end) return false;
    const unsigned tag = *pos;
    const bool compact = tag >= 236 && tag <= 238;
    if (compact || (tag == 255 && end - pos >= 3 && (pos[2] & 128))) {
      const unsigned width = compact ? 3 : 4;
      if (remaining || size_t(end - pos) < width) return false;
      unsigned distance;
      if (compact) {
        distance = 1 + pos[1] + 256 * (pos[2] & 63);
        remaining = 3 + (tag - 236) * 4 + (pos[2] >> 6);
      } else {
        distance = pos[1] + 256 * pos[3];
        remaining = pos[2] & 127;
      }
      if (!distance || distance > size_t(pos - begin) || remaining < 3) return false;
      limit = pos;
      resume = pos + width;
      pos -= distance;
      if ((*pos >= 236 && *pos <= 238) || (*pos == 255 && (pos[2] & 128))) return false;
    }
    if (!residual<116>(x, y, on, edgeTable.words)) return false;
    if (remaining) {
      if (pos > limit) return false;
      if (!--remaining) pos = resume;
    }
    return true;
  }
};

inline int unzig(int v) { return (v >> 1) ^ -(v & 1); }
struct TileScale {
  int64_t factor;
  int left, fullWidth;
};

// Gray steps. Even splits coverage at 25, 50 and 75 percent. Mono is black from 38 percent.
enum class Shades : uint8_t { Usual, Even, Mono };

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC push_options
#pragma GCC optimize("O2")
#endif
template<bool tiled, bool axis=false> struct ScanRaster {
  uint16_t* hits;
  uint8_t* count;
  uint16_t* ink;
  int rows;
  std::conditional_t<tiled, TileScale, int> scale;
  int width, height, band;
  Point origin;
  bool tiny;
  int stride;
  bool overflow;
  bool optical;
  Shades shades = Shades::Usual;

  bool line(Point a, Point b) {
    static_assert(!axis || !tiled);
    if (a.y == b.y) return true;
    int sign = a.y > b.y;
    if (sign) { Point t = a; a = b; b = t; }
    // Untiled contours stay inside the glyph, so sample indices are nonnegative.
    auto sample = [](int y) {
      if constexpr (axis) return int(unsigned(y+STEP/2-1)/STEP);
      return (y+STEP/2-1)/STEP;
    };
    int first = sample(a.y) - band*SAMPLES;
    int stop = sample(b.y) - band*SAMPLES;
    if (first < 0) first = 0;
    if (stop > rows*SAMPLES) stop = rows*SAMPLES;
    if (first >= stop) return true;
    int dy = b.y-a.y;
    int dx = b.x-a.x;
    if constexpr (tiled) {
      const int left = scale.left * UNIT;
      const int right = left + width * UNIT;
      if (a.x <= left && b.x <= left) { a.x = left; dx = 0; }
      if (a.x >= right && b.x >= right) { a.x = right; dx = 0; }
    }
    auto insert = [&](int i, uint16_t hit) {
      auto& n = count[i];
      if (n == stride) { overflow=true; return false; }
      uint16_t* row = hits+i*stride;
      int j = n++;
      while (j && row[j-1] > hit) { row[j] = row[j-1]; --j; }
      row[j] = hit;
      return true;
    };
    if constexpr (!tiled) {
      if (!dx) {
        const uint16_t hit = a.x*2+sign;
        for (int i = first; i < stop; ++i) {
          if (!insert(i, hit)) return false;
        }
        return true;
      }
    }
    using Product = std::conditional_t<tiled, int64_t, int>;
    Product numerator = Product((band*SAMPLES+first)*STEP+STEP/2-a.y)*dx;
    // Untiled edges divide once or twice and then step from line to line, with the same result as
    // dividing on every line. The sign of dx is kept apart because division rounds towards zero.
    int moved = 0, rest = 0, stepWhole = 0, stepRest = 0;
    if constexpr (!tiled) {
      const int n = dx < 0 ? -numerator : numerator;
      moved = n / dy;
      rest = n - moved * dy;
      if (stop - first > 1) {
        const int s = STEP * (dx < 0 ? -dx : dx);
        stepWhole = s / dy;
        stepRest = s - stepWhole * dy;
      }
    }
    for (int i=first;i<stop;++i, numerator+=Product(STEP)*dx) {
      int x = a.x;
      if constexpr (tiled) {
        if (dx) {
          x += numerator >= INT32_MIN && numerator <= INT32_MAX ? int(numerator)/dy : int(numerator/dy);
        }
      } else {
        x += dx < 0 ? -moved : moved;
        moved += stepWhole;
        rest += stepRest;
        if (rest >= dy) {
          rest -= dy;
          ++moved;
        }
      }
      if constexpr (tiled) {
        // Preserve winding across tile boundaries, including holes and overlapping contours.
        x -= scale.left * UNIT;
        if (x < 0) x = 0;
        if (x > width * UNIT) x = width * UNIT;
      }
      if (!insert(i, x*2+sign)) return false;
    }
    return true;
  }

  bool curve(Point a, Point c, Point b) {
    const int start = band*UNIT;
    const int end = (band+rows)*UNIT;
    if ((a.y<start && b.y<start && c.y<start) || (a.y>=end && b.y>=end && c.y>=end)) return true;
    if constexpr (tiled) {
      // Outside the tile the entire curve contributes only its net winding.
      const int left = scale.left * UNIT;
      const int right = left + width * UNIT;
      if ((a.x<=left && c.x<=left && b.x<=left) || (a.x>=right && c.x>=right && b.x>=right))
        return line(a,b);
    }
    int dx = a.x-2*c.x+b.x;
    int dy = a.y-2*c.y+b.y;
    if (dx >= -16 && dx <= 16 && dy >= -16 && dy <= 16) return line(a,b);
    Point l = middle(a,c), r = middle(c,b), m = middle(l,r);
    return curve(a,l,m) && curve(m,r,b);
  }

  Point project(int x, int y) const {
    int64_t factor;
    if constexpr (tiled) factor = scale.factor;
    else factor = scale;
    return {int(((x*factor+32768)>>16)-origin.x), int(origin.y-((y*factor+32768)>>16))};
  }
  bool inside(Point p) const {
    int bound = width;
    if constexpr (tiled) bound = scale.fullWidth;
    return p.x>=0 && p.y>=0 && p.x<=bound*UNIT && p.y<=height*UNIT;
  }
  template<class Decoder = Cursor> bool contour(Decoder cursor, int x, int y) {
    int header = cursor.read();
    if (header < 2) return false;
    bool allOff = header&1;
    Point first = project(x,y);
    if (!inside(first)) return false;
    Point current = first, control = first, start = first;
    bool pending = allOff;
    int previousX=0,previousY=0;
    bool swapped=false;
    for (int i=1;i<(header>>1);++i) {
      int dx,dy;
      bool on;
      if (!cursor.delta(dx,dy,on)) return false;
      if(cursor.packed && !cursor.card) {
        if(previousX<0)dx=-dx;
        if(previousY<0)dy=-dy;
        if(swapped){int tmp=dx;dx=dy;dy=tmp;}
        swapped=(dy<0?-dy:dy)>(dx<0?-dx:dx);
        previousX=swapped?dy:dx;
        previousY=swapped?dx:dy;
      }
      x+=dx;
      y+=dy;
      if (x < -8192 || x > 8192 || y < -8192 || y > 8192) return false;
      Point p=project(x,y);
      if (!inside(p)) return false;
      if (on) {
        if (allOff || !(pending ? curve(current,control,p) : line(current,p))) return false;
        current=p;
        pending=false;
      } else {
        if (pending) {
          Point m=middle(control,p);
          if (allOff && i==1) start=m;
          else if (!curve(current,control,m)) return false;
          current=m;
        }
        pending=true;
        control=p;
      }
    }
    if (allOff) {
      Point m=middle(control,first);
      return curve(current,control,m) && curve(m,first,start);
    }
    return pending ? curve(current,control,start) : line(current,start);
  }
  // A closed contour whose points are already in pixels.
  template<class Outline> bool points(const Outline& o, unsigned first, unsigned end) {
    auto at = [&](unsigned i) { return Point{o.x[i], o.y[i]}; };
    Point start = at(first);
    const bool offStart = !o.isOn(first);
    if (offStart) start = o.isOn(end - 1) ? at(end - 1) : middle(at(end - 1), start);
    Point current = start, control = start;
    bool pending = false;
    for (unsigned i = first + !offStart; i < end; ++i) {
      const Point p = at(i);
      if (o.isOn(i)) {
        if (!(pending ? curve(current, control, p) : line(current, p))) return false;
        current = p;
        pending = false;
      } else {
        if (pending) {
          const Point m = middle(control, p);
          if (!curve(current, control, m)) return false;
          current = m;
        }
        control = p;
        pending = true;
      }
    }
    return pending ? curve(current, control, start) : line(current, start);
  }
  template<bool differences=false>
  bool emit(uint8_t* output, int firstRow=0, int pitch=0, int firstCol=0) {
    for (int row=0;row<rows && band+row<height;++row) {
      memset(ink,0,(width + (differences ? 2 : 0))*sizeof(uint16_t));
      for (int i=row*SAMPLES;i<(row+1)*SAMPLES;++i) {
        int winding=0, left=0;
        for (int j=0;j<count[i];++j) {
          int hit=hits[i*stride+j], right=hit>>1;
          if (!winding) left=right;
          winding += (hit&1) ? -1 : 1;
          if (winding) continue;
          if constexpr (differences) {
            // Each edge changes coverage across two columns. The two trailing
            // slots absorb edges exactly on the right boundary.
            const unsigned l = unsigned(left) / UNIT, r = unsigned(right) / UNIT;
            const unsigned lo = unsigned(left) % UNIT, hi = unsigned(right) % UNIT;
            ink[l] += UNIT - lo;
            ink[l+1] += lo;
            ink[r] -= UNIT - hi;
            ink[r+1] -= hi;
          } else {
            while (left<right) {
              int col=left/UNIT;
              int stop=(col+1)*UNIT;
              if (stop>right) stop=right;
              ink[col]+=stop-left;
              left=stop;
            }
          }
        }
        if (winding) return false;
      }
      uint16_t coverage = 0;
      int offset;
      if constexpr (tiled) offset=(band+row-firstRow)*pitch+firstCol;
      else offset=(band+row)*width;
      int col=0;
      auto shade=[&](int x) {
        unsigned value = ink[x];
        if constexpr (differences) {
          // Visit columns in order. Unsigned wrap cancels as the deltas accumulate.
          coverage += value;
          value = coverage;
        }
        if (shades != Shades::Usual) {
          constexpr unsigned quarter = UNIT*SAMPLES/4;
          if (shades == Shades::Mono) return value >= quarter*3/2 ? 3u : 0u;
          return value >= 3*quarter ? 3u : value / quarter;
        }
        if(optical){
          constexpr unsigned unit=UNIT*SAMPLES/512;
          return unsigned(value>=100*unit)+unsigned(value>=272*unit)+unsigned(value>=432*unit);
        }
        unsigned level=(value*3+UNIT*SAMPLES/2)/(UNIT*SAMPLES);
        return tiny && !level && value>=UNIT*SAMPLES/16 ? 1u : level;
      };
      while (col<width && (offset&3)) {
        output[offset/4] |= shade(col++) << (6-2*(offset%4));
        ++offset;
      }
      for (;col+4<=width;col+=4,offset+=4) {
        unsigned a=shade(col), b=shade(col+1), c=shade(col+2), d=shade(col+3);
        output[offset/4]=(a<<6)|(b<<4)|(c<<2)|d;
      }
      for (;col<width;++col,++offset) output[offset/4] |= shade(col) << (6-2*(offset%4));
    }
    return true;
  }
};

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif

template<int Rows, bool small=false, bool differences=false, bool phrases=false, bool axis=false> int render(BandWorkspace<Rows>* memory, const uint8_t* refs, int count, const uint8_t* data, size_t length,
                      int em, int ppem, int left, int top, int width, int height, uint8_t* out, size_t capacity,bool packed=false, unsigned hint=0, bool bars=false) {
  if (!memory || !refs || !out || !data || em<256 || em>16384 || ppem<1 || ppem>255 ||
      left < -1024 || left>1024 || top < -1024 || top>1024 || width<0 || width>CONTOUR_WIDTH ||
      height<0 || height>255 || count<0 || count>255) return -1;
  size_t bytes=(width*height+3)/4;
  if (bytes>capacity) return -2;
  memset(out,0,bytes);
  ScanRaster<false,axis> raster{memory->hits,memory->count,memory->ink,Rows,int(((int64_t)ppem*UNIT*65536+em/2)/em),width,height,0,
                {left*UNIT,top*UNIT},ppem<=13 && width<=6 && height<=6,MAX_HITS,false,!small && ppem>=17 && ppem<=25};
  constexpr int slots=BandWorkspace<Rows>::capacity;
  if constexpr (Rows>1) {
    const int target=small ? (hint>=8 && hint<=24 ? hint : 16) : 8;
    const int wanted=height>0 ? slots/height : MAX_HITS;
    raster.stride=wanted>MAX_HITS ? MAX_HITS : wanted<target ? target : wanted;
  }
  while (raster.band<height) {
    raster.rows=slots/raster.stride;
    if (raster.rows>height-raster.band) raster.rows=height-raster.band;
    memset(raster.count,0,raster.rows*SAMPLES);
    const int64_t low=(int64_t(raster.origin.y)-(raster.band+raster.rows)*UNIT)*65536+160LL*raster.scale-32768;
    const int64_t high=(int64_t(raster.origin.y)-raster.band*UNIT)*65536+160LL*raster.scale+32768;
    const int64_t step=72LL*raster.scale;
    for (int i=0;i<count;++i) {
      int x,y;
      size_t offset;
      if constexpr(small) {
        const uint8_t* p=refs+i*5;
        const int a=p[4]>>4,b=p[4]&15;
        if ((a && a*step>high) || (b<15 && (b+1)*step<low)) continue;
        x=p[0]+256*(p[1]&3);
        y=(p[1]>>2)+64*(p[2]&31)-256;
        offset=(p[2]>>5)+8*(p[3]&127);
        packed=(p[3]&128)!=0;
      } else {
        const uint8_t* p=refs+i*5;
        if (bars && (p[4] & 128)) {
          const int l = p[0] + ((p[1] & 3) << 8);
          const int t = (p[1] >> 2) + ((p[2] & 15) << 6) - 128;
          const int length = (p[2] >> 4) + ((p[3] & 63) << 4);
          const int weight = p[4] & 127;
          const bool horizontal = p[3] & 64;
          const Point a = raster.project(l, t);
          const Point b = raster.project(l + (horizontal ? length : weight), t - (horizontal ? weight : length));
          if (!raster.inside(a) || !raster.inside(b)) return -3;
          if (!raster.line({b.x,a.y}, b) || !raster.line({a.x,b.y}, a)) {
            if (!raster.overflow || raster.stride == MAX_HITS) return -3;
            break;
          }
          continue;
        }
        x=int(p[0]+256*(p[1]&15))-2048;
        y=int((p[1]>>4)+16*p[2])-2048;
        offset=p[3]+256*p[4];
      }
      if (offset>=length) return -3;
      Cursor cursor{data+offset,data+length,packed,small};
      bool ok;
      if constexpr (phrases) {
        ok = raster.contour(PhraseCursor{cursor, data}, x, y);
      } else {
        ok = raster.contour(cursor, x, y);
      }
      if (!ok) {
        if (!raster.overflow || raster.stride==MAX_HITS) return -3;
        break;
      }
    }
    if (raster.overflow) {
      raster.overflow=false;
      raster.stride=MAX_HITS;
      continue;
    }
    if ((differences || phrases) && width <= CONTOUR_WIDTH - 2) {
      if (!raster.template emit<true>(out)) return -4;
    } else if (!raster.emit(out)) return -4;
    raster.band+=raster.rows;
  }
  return int(bytes);
}

}  // namespace inktype
}  // namespace freeink
