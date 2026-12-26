# Windows PowerShell 5.1. Coordinates are 1080p design units. PNG output is 3x.
param([string]$OutputDirectory = (Join-Path $PSScriptRoot '..\data\themes'))
$ErrorActionPreference = 'Stop'
Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition @'
using System;
using System.IO;
using System.Drawing;
using System.Drawing.Imaging;
using System.Drawing.Drawing2D;
using System.Runtime.InteropServices;

public static class StarArt {
    const int S=3;
    static string dir, key;
    struct RGB {
        public double r,g,b;
        public RGB(int hex) { r=hex>>16; g=(hex>>8)&255; b=hex&255; }
        public RGB Mix(RGB c,double t) {
            t=Sat(t);
            return new RGB { r=r+(c.r-r)*t,g=g+(c.g-g)*t,b=b+(c.b-b)*t };
        }
        public int Pixel(double a,double d) {
            return (Byte(a*255)<<24)|(Byte(r+d)<<16)|(Byte(g+d)<<8)|Byte(b+d);
        }
    }
    static int Byte(double v) { return (int)Math.Min(255,Math.Max(0,v+.5)); }
    static double Sat(double x) { return Math.Max(0,Math.Min(x,1)); }
    static double Bell(double x) { return Math.Exp(-x*x); }
    static double Smooth(double x) { x=Sat(x); return x*x*(3-2*x); }
    static double Box(double x,double y,double w,double h,double r) {
        double dx=Math.Abs(x-w*.5)-w*.5+r,dy=Math.Abs(y-h*.5)-h*.5+r;
        return Math.Min(Math.Max(dx,dy),0)+Math.Sqrt(Math.Pow(Math.Max(dx,0),2)+Math.Pow(Math.Max(dy,0),2))-r;
    }
    static Bitmap Raster(int w,int h,Func<double,double,double,int> shader) {
        var bmp=new Bitmap(w*S,h*S,PixelFormat.Format32bppArgb);
        var data=bmp.LockBits(new Rectangle(0,0,w*S,h*S),ImageLockMode.WriteOnly,PixelFormat.Format32bppArgb);
        int[] row=new int[w*S];
        Random random=new Random(2210);
        for(int y=0;y<h*S;y++) {
            for(int x=0;x<row.Length;x++)
                row[x]=shader((x+.5)/S,(y+.5)/S,(random.NextDouble()-random.NextDouble())*1.35);
            Marshal.Copy(row,0,IntPtr.Add(data.Scan0,y*data.Stride),row.Length);
        }
        bmp.UnlockBits(data);
        return bmp;
    }
    static void Save(Bitmap bmp,string name) {
        using(bmp) bmp.Save(Path.Combine(dir,name+".png"),ImageFormat.Png);
    }
    static Graphics Canvas(Bitmap b) {
        Graphics g=Graphics.FromImage(b);
        g.SmoothingMode=SmoothingMode.AntiAlias;
        g.PixelOffsetMode=PixelOffsetMode.HighQuality;
        g.ScaleTransform(S,S);
        return g;
    }
    static void Flare(Graphics g,float x,float y,float r,Brush ink) {
        var state=g.Save();
        g.TranslateTransform(x,y);
        g.ScaleTransform(r*.82f,r);
        using(var p=new GraphicsPath()) {
            p.AddBezier(0,-1,.11f,-.22f,.18f,-.1f,1,0);
            p.AddBezier(1,0,.18f,.1f,.11f,.22f,0,1);
            p.AddBezier(0,1,-.11f,.22f,-.18f,.1f,-1,0);
            p.AddBezier(-1,0,-.18f,-.1f,-.11f,-.22f,0,-1);
            g.FillPath(ink,p);
        }
        g.Restore(state);
    }
    static void Crest(Graphics g,float x,float y,float scale) {
        var state=g.Save();
        g.TranslateTransform(x,y); g.ScaleTransform(scale,scale); g.RotateTransform(9);
        using(var silver=new LinearGradientBrush(new PointF(0,-36),new PointF(0,36),Color.White,Color.FromArgb(214,213,255))) {
            Flare(g,0,0,36,silver);
            Flare(g,18,-23,6,Brushes.White);
            Flare(g,-20,20,3.5f,Brushes.White);
        }
        g.RotateTransform(-36);
        using(var orbit=new GraphicsPath()) {
            orbit.AddBezier(-17,-9,-57,-6,-47,13,5,10);
            orbit.AddBezier(5,10,45,8,62,-7,21,-10);
            orbit.AddBezier(21,-10,56,-6,40,4,5,7);
            orbit.AddBezier(5,7,-36,10,-53,-3,-17,-9);
            g.FillPath(Brushes.White,orbit);
        }
        g.Restore(state);
    }
    static void Lettering(Graphics g,string text,float cx,float cy,float height,float gap,string family) {
        using(var face=new FontFamily(family))
        using(var word=new GraphicsPath(FillMode.Winding)) {
            float pos=0;
            foreach(char ch in text) {
                if(ch==' ') { pos+=height*.55f; continue; }
                using(var glyph=new GraphicsPath())
                using(var m=new Matrix()) {
                    glyph.AddString(ch.ToString(),face,0,100,Point.Empty,StringFormat.GenericTypographic);
                    RectangleF bounds=glyph.GetBounds();
                    float s=height/72;
                    m.Translate(pos-bounds.Left*s,0); m.Scale(s,s);
                    glyph.Transform(m); word.AddPath(glyph,false);
                    pos+=bounds.Width*s+gap;
                }
            }
            RectangleF b=word.GetBounds();
            using(var m=new Matrix()) {
                m.Translate(cx-b.Left-b.Width/2,cy-b.Top-b.Height/2);
                word.Transform(m);
            }
            g.FillPath(Brushes.White,word);
        }
    }
    static RGB white=new RGB(0xffffff);
    static RGB night,baseInk,vivid,light,pearl,body,edge,accent,select,action,off;
    static void Silk(bool intro) {
        int w=intro?468:520,h=intro?234:116;
        Bitmap bmp=Raster(w,h,delegate(double x,double y,double noise) {
            double u=x/w,v=y/h;
            double dist=Box(x,y,w,intro?h:h+22,20);
            double t=intro?Math.Abs(u-.50)*1.85:u;
            RGB c=night.Mix(baseInk,.35+.47*t+.22*(1-v));
            c=c.Mix(vivid,Bell((t-.83)/.53)*(.43+.30*(1-v)));
            c=c.Mix(light,Bell((t-.96)/.25)*Bell((v-.11)/.78)*.83);
            double a=intro ? .97-.35*u+.11*Math.Sin(u*5.6+.9) : 1.11-.77*u+.22*Math.Sin(6.9*u-2.7);
            double b=intro ? .64+.27*u-.15*Math.Sin(u*5.8+1.6) : .96-.84*u+.31*Math.Sin(5.6*u-2.45);
            double k=intro ? .45+.50*t : Smooth((u-.20)/.63);
            c=c.Mix(light,.52*k*Bell((v-b)/.26));
            c=c.Mix(pearl,.91*k*Bell((v-b)/(v<b?.018:.112)));
            c=c.Mix(vivid,.68*k*Bell((v-a+.125)/.19));
            c=c.Mix(pearl,k*.92*Bell((v-a)/(v<a?.10:.018)));
            c=c.Mix(white,k*Bell((v-a)/.009));
            double f=intro?1.11-.39*t:.96-.49*u+.235*Math.Sin(6*u-1.85);
            c=c.Mix(baseInk,.67*k*Smooth((v-f)*22));
            c=c.Mix(light,.50*k*Bell((v-f-.12)/.11));
            c=c.Mix(pearl,k*.78*Bell((v-f)/.012));
            double thread=v-a+.06+.11*u;
            c=c.Mix(white,k*(.52*Bell(thread/.004)+.24*Bell((thread+.022)/.003)));
            if(intro) c=c.Mix(night,.75*Bell((u-.5)/.34)).Mix(vivid,.40*Bell((u-.5)/.26)*Bell((v-.30)/.42));
            else c=c.Mix(vivid,.35*Bell((u-.13)/.22)*Bell((v-.52)/.71));
            c=c.Mix(white,.42*Sat((dist+1)*S));
            return c.Pixel(Sat(.5-dist*S),noise);
        });
        using(var g=Canvas(bmp)) {
            var rng=new Random(39);
            for(int i=0;i<(intro?104:73);i++) {
                float x=10+(float)rng.NextDouble()*(w-20),y=9+(float)rng.NextDouble()*(h-18);
                if(intro ? (x>135 && x<333) : (x<237 && x>22 && y>14 && y<100)) continue;
                float r=.23f+(float)rng.NextDouble()*.78f;
                using(var ink=new SolidBrush(Color.FromArgb(rng.Next(58,218),Color.White)))
                    g.FillEllipse(ink,x-r,y-r,2*r,2*r);
            }
            if(intro) {
                Flare(g,75,59,7,Brushes.White); Flare(g,384,94,10,Brushes.White);
                Flare(g,357,47,4,Brushes.White); Flare(g,104,141,4,Brushes.White);
            } else {
                Crest(g,61,58,1);
                Lettering(g,"STAR",172,49,34,6,"Century Gothic");
                Lettering(g,"STORY MODE",172,82,8.2f,4.6f,"Segoe UI Semibold");
                Flare(g,315,35,6,Brushes.White); Flare(g,426,64,9,Brushes.White);
                Flare(g,335,25,2.8f,Brushes.White); Flare(g,478,89,4,Brushes.White);
            }
        }
        Save(bmp,(intro?"intro_":"banner_")+key);
    }
    // The rounded caps and middle share the same horizontal shadow field.
    static void Panel() {
        for(int i=0;i<3;i++) {
            int h=i==1?8:72, offset=i==0?-24:i==1?90:152;
            Save(Raster(568,h,delegate(double x,double y,double noise) {
                x-=24; y+=offset;
                double d=Box(x,y,520,200,20);
                double shadow=Box(x,y-5,520,200,20);
                if(d>0) return new RGB(0x080517).Pixel(.37*Bell(Math.Max(0,shadow)/11)+.13*Bell(d/4),0);
                RGB c=body.Mix(edge,.85*Bell(x/300)+.31*Bell((x-510)/95));
                c=c.Mix(accent,.30*Sat((d+1)*S));
                return c.Pixel(.962,noise*.42);
            }),new[]{"top_","mid_","bottom_"}[i]+key);
        }
    }
    static void Chip(string name,int w,int h,int r,RGB fill,RGB rim,double line,double alpha) {
        Save(Raster(w,h,delegate(double x,double y,double noise) {
            double d=Box(x,y,w,h,r);
            RGB c=fill.Mix(white,.055*(1-y/h)).Mix(rim,line*Sat((d+1)*S));
            return c.Pixel(alpha*Sat(.5-d*S),noise*.46);
        }),name+"_"+key);
    }
    static void Theme(string id,int deep,int baseColor,int silk,int glow,int high,int bg,int edgeColor,int accentColor,int selected,int actionColor,int muted) {
        key=id;
        night=new RGB(deep); baseInk=new RGB(baseColor); vivid=new RGB(silk);
        light=new RGB(glow); pearl=new RGB(high); body=new RGB(bg); edge=new RGB(edgeColor);
        accent=new RGB(accentColor); select=new RGB(selected); action=new RGB(actionColor); off=new RGB(muted);
        Silk(false); Silk(true); Panel();
        Save(Raster(508,48,delegate(double x,double y,double noise) {
            double d=Box(x-6,y-6,496,36,11);
            if(d>0) return vivid.Pixel(.32*Bell(d/3.1),0);
            double u=x/508;
            RGB c=select.Mix(action,Smooth(u)*.64).Mix(white,.065*Bell((u-.29)/.34));
            c=c.Mix(accent,.62*Sat((d+1)*S)).Mix(accent,Sat(.5-S*Box(x-12,y-15,3,18,1.5)));
            return c.Pixel(1,noise);
        }),"sel_"+key);
        Chip("info",496,98,13,body.Mix(accent,key=="pearl_violet"?.12:.095),accent,.20,.98);
        Chip("compact",520,42,21,body,accent,.56,.98);
        Chip("thumb",4,168,2,accent,accent,0,1);
        foreach(int w in new[]{70,178}) {
            string prefix=w==70?"":"wide_";
            Chip(prefix+"on",w,24,12,accent,white,.34,1);
            Chip(prefix+"off",w,24,12,off,accent,.22,1);
            Chip(prefix+"action",w,24,12,action,accent,.41,1);
        }
    }
    static void Icon(string name,bool dark,Action<Graphics,Pen> render) {
        var b=new Bitmap(24*S,24*S);
        using(var g=Canvas(b))
        using(var p=new Pen(dark?Color.FromArgb(62,36,111):Color.FromArgb(244,242,255),1.7f)) {
            p.StartCap=p.EndCap=LineCap.Round; p.LineJoin=LineJoin.Round;
            render(g,p);
        }
        Save(b,name+(dark?"_ink":"_snow"));
    }
    public static void Build(string output) {
        dir=output;
        foreach(bool dark in new[]{true,false}) {
            Icon("player",dark,(g,p)=>{
                g.DrawEllipse(p,8,3,8,8); g.DrawBezier(p,4,21,4,11,20,11,20,21); });
            Icon("camera",dark,(g,p)=>{
                g.DrawPolygon(p,new[]{new Point(3,7),new Point(7,7),new Point(9,4),new Point(15,4),new Point(17,7),new Point(21,7),new Point(21,20),new Point(3,20)});
                g.DrawEllipse(p,8,9,8,8); });
            Icon("vehicles",dark,(g,p)=>{
                g.DrawPolygon(p,new[]{new Point(3,12),new Point(6,6),new Point(18,6),new Point(21,12),new Point(21,18),new Point(3,18)});
                g.DrawLine(p,4,11,20,11); g.DrawLine(p,6,14,8,14); g.DrawLine(p,16,14,18,14);
                g.DrawLine(p,5,18,5,20); g.DrawLine(p,19,18,19,20); });
            Icon("weapons",dark,(g,p)=>{
                g.DrawEllipse(p,4,4,16,16);
                g.DrawLine(p,2,12,7,12); g.DrawLine(p,17,12,22,12);
                g.DrawLine(p,12,2,12,7); g.DrawLine(p,12,17,12,22); g.DrawEllipse(p,11,11,2,2); });
            Icon("teleport",dark,(g,p)=>{
                g.DrawBezier(p,12,22,-12,-3,36,-3,12,22); g.DrawEllipse(p,9,7,6,6); });
            Icon("world",dark,(g,p)=>{
                g.DrawEllipse(p,2.5f,2.5f,19,19); g.DrawEllipse(p,8,2.5f,8,19); g.DrawLine(p,3,12,21,12); });
            Icon("settings",dark,(g,p)=>{
                for(int i=0;i<3;i++) {
                    int x=i==1?15:9,y=5+i*7;
                    g.DrawLine(p,3,y,x-3,y); g.DrawLine(p,x+3,y,21,y); g.DrawEllipse(p,x-2.5f,y-2.5f,5,5);
                } });
            Icon("chevron",dark,(g,p)=>{g.DrawLine(p,9,5,16,12);g.DrawLine(p,16,12,9,19);});
            Icon("spark",dark,(g,p)=>{using(var ink=new SolidBrush(p.Color)) Flare(g,12,12,11,ink);});
        }
        var crest=Raster(128,128,(x,y,n)=>white.Pixel(.34*Bell((x-64)/28)*Bell((y-64)/26),0));
        using(var g=Canvas(crest)) Crest(g,64,64,1.23f);
        Save(crest,"crest");
        var title=new Bitmap(200*S,60*S);
        using(var g=Canvas(title)) Lettering(g,"STAR",100,30,39,9,"Century Gothic");
        Save(title,"title");
        Save(Raster(104,160,(x,y,n)=>white.Pixel(.4*Bell((x-52+(y-80)*.24)/12)*Bell((y-80)/51),0)),"sheen");
        Save(Raster(516,282,(x,y,n)=>new RGB(0x07031a).Pixel(.54*Bell(Math.Max(0,Box(x-24,y-29,468,234,20))/12),0)),"intro_shadow");
        key="badge";
        Chip("exp",48,22,11,new RGB(0x773e14),new RGB(0xffc376),.8,1);
        Theme("royal_amethyst",0x190938,0x5421a2,0x9154fc,0xd6bcff,0xfffaff,0x160f2b,0x271846,0xd5bbff,0x6536b5,0x45257c,0x332a4a);
        Theme("pearl_violet",0x301763,0x7551b8,0xb392f8,0xebeaff,0xffffff,0xf8f6ff,0xede7ff,0x5633a8,0xc8b5ff,0xe4d8ff,0xe5e1f1);
        Theme("vice_sunset",0x300e3a,0x96205f,0xf5498e,0xffab81,0xfff3ca,0x200f24,0x3b1634,0xffb1ce,0x94265c,0x651940,0x46273e);
        Theme("starlight_gold",0x111222,0x574127,0xc28b40,0xffd58b,0xfffce1,0x121421,0x232333,0xffda8d,0x705129,0x483724,0x30313e);
        Theme("midnight_ocean",0x041939,0x084a87,0x078ed9,0x66e2f9,0xe8ffff,0x07192c,0x0e2b45,0x89e5ff,0x075b90,0x0b3e60,0x203a50);
        Theme("obsidian_crimson",0x180911,0x74122c,0xe42346,0xff8999,0xffe7de,0x140f17,0x30151f,0xffabb6,0x942037,0x5a182c,0x402331);
        Theme("kerosene_amber",0x0c0b0e,0x732d0b,0xff7a18,0xffb347,0xffd580,0x0c0b0e,0x161210,0xffb347,0x9e4410,0x5c280d,0x28201c);
    }
}
'@
$dir = [IO.Directory]::CreateDirectory($OutputDirectory)
[StarArt]::Build($dir.FullName)
