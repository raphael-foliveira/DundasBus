#include "Plugin.h"
#include "Dsp.h"
#include "ReductionMeter.h"
#include "public.sdk/source/common/pluginview.h"
#include "pluginterfaces/base/keycodes.h"
#include <windows.h>
#include <windowsx.h>
#include <objidl.h>
#include <gdiplus.h>
#include <cstring>
#include <cwchar>
#include <memory>
#include <optional>
#include <chrono>

using namespace Steinberg;
using namespace Steinberg::Vst;
using namespace Gdiplus;

namespace dundasbus {
namespace {
constexpr int width=992,height=500;
constexpr wchar_t windowClass[]=L"DundasBusEditor_45DE16C2";
const ViewRect initialRect(0,0,width,height);
const Color back(15,19,26), panel(25,31,41), field(34,42,54), edge(49,60,75),
            white(238,244,249), dim(164,178,196), muted(110,128,149),
            mint(96,232,196), lilac(186,157,255), gold(255,185,98),
            ice(119,191,252), salmon(255,130,126);
using Str=std::wstring;
Color fade(Color c,int alpha) { return Color(BYTE(alpha),c.GetR(),c.GetG(),c.GetB()); }
Color shade(Color c,float factor) {
    auto channel=[factor](BYTE v){return BYTE(std::min(255.f,v*factor));};
    return Color(channel(c.GetR()),channel(c.GetG()),channel(c.GetB()));
}
Str wide(const std::string& s) { return {s.begin(),s.end()}; }
Str num(double x,int digits=1)
{
    wchar_t buf[40];
    swprintf_s(buf,L"%.*f",digits,x);
    return buf;
}
void roundedPath(GraphicsPath& path, float x, float y, float w, float h, float r)
{
    path.AddArc(x, y, r, r, 180.f, 90.f);
    path.AddArc(x + w - r, y, r, r, 270.f, 90.f);
    path.AddArc(x + w - r, y + h - r, r, r, 0.f, 90.f);
    path.AddArc(x, y + h - r, r, r, 90.f, 90.f);
    path.CloseFigure();
}

void rounded(Graphics& canvas, float x, float y, float w, float h, float r, Color fill, Color edge)
{
    GraphicsPath path;
    roundedPath(path, x, y, w, h, r);
    SolidBrush brush(fill);
    Pen pen(edge);
    canvas.FillPath(&brush, &path);
    canvas.DrawPath(&pen, &path);
}


struct Art {
    Graphics& g;
    void box(float x,float y,float w,float h,Color fill,Color rim,float radius=12) {
        rounded(g,x,y,w,h,radius,fill,rim);
    }
    void text(const Str& t,float x,float y,float w,float h,float size,Color c,bool bold=false,bool center=true) {
        Font font(L"Segoe UI",size,bold?FontStyleBold:FontStyleRegular,UnitPixel);
        SolidBrush brush(c);
        StringFormat fmt;
        fmt.SetAlignment(center?StringAlignmentCenter:StringAlignmentNear);
        fmt.SetLineAlignment(StringAlignmentCenter);
        fmt.SetFormatFlags(StringFormatFlagsNoWrap|StringFormatFlagsNoClip);
        g.DrawString(t.c_str(),-1,&font,RectF(x,y,w,h),&fmt,&brush);
    }
    void line(float x,float y,float u,float v,Color c,float w=1) {
        Pen p(c,w);
        p.SetLineCap(LineCapRound,LineCapRound,DashCapRound);
        g.DrawLine(&p,x,y,u,v);
    }
    void dot(float x,float y,float r,Color fill,Color rim,float w=1) {
        SolidBrush b(fill);
        Pen p(rim,w);
        g.FillEllipse(&b,x-r,y-r,2*r,2*r);
        g.DrawEllipse(&p,x-r,y-r,2*r,2*r);
    }
    void power(float x,float y,Color c) {
        Pen p(c,1.8f);
        p.SetLineCap(LineCapRound,LineCapRound,DashCapRound);
        g.DrawArc(&p,x-6.f,y-5.5f,12.f,12.f,-53.f,286.f);
        line(x,y-7,x,y-.5f,c,1.8f);
    }
};

struct StageDisplay {
    PeakDisplay left,right;
    double vu=0,lastAudio=0;
    bool over()const{return left.held>0 || right.held>0;}
    bool update(Levels l,double t){
        bool a=left.update(l.left,t),b=right.update(l.right,t);
        double prev=vu;
        if(l.vu>=0){vu=l.vu;lastAudio=t;}
        else if(t-lastAudio>.14)vu=vu<.0001?0:vu*.82;
        return a||b||prev!=vu;
    }
};
// A private settings control, not a host parameter.
constexpr int latencySwitch=parameterCount;
struct Zone {int id,choice;RectF bounds;};
class Editor final : public CPluginView {
public:
    explicit Editor(Controller* owner) : CPluginView(&initialRect), controller(owner)
    {
        v=defaults;
    }
    ~Editor() override { close(); }

    tresult PLUGIN_API isPlatformTypeSupported(FIDString type) override
    {
        return type && std::strcmp(type, kPlatformTypeHWND) == 0 ? kResultTrue : kResultFalse;
    }

    tresult PLUGIN_API attached(void* parent, FIDString type) override
    {
        if (!parent || window || isPlatformTypeSupported(type) != kResultTrue)
            return kResultFalse;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           windowClass, &instance);
        if (!instance)
            return kResultFalse;
        WNDCLASSW wc {};
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = dispatch;
        wc.hInstance = instance;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = windowClass;
        if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            return kResultFalse;
        GdiplusStartupInput startup;
        if (GdiplusStartup(&graphicsToken, &startup, nullptr) != Ok)
            return kResultFalse;
        window = CreateWindowExW(0, windowClass, L"DundasBus", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                                 0, 0, rect.getWidth(), rect.getHeight(), static_cast<HWND>(parent),
                                 nullptr, instance, this);
        if (!window) {
            close();
            return kResultFalse;
        }
        controller->pollMeters();
        sumLight=ampLight=clipLight={};
        sync();
        SetTimer(window,1,24,nullptr);
        return CPluginView::attached(parent, type);
    }

    tresult PLUGIN_API removed() override
    {
        close();
        return CPluginView::removed();
    }

    tresult PLUGIN_API onSize(ViewRect* size) override
    {
        if (!size || size->getWidth() <= 0 || size->getHeight() <= 0)
            return kInvalidArgument;
        dirty=true;
        if (window)
            SetWindowPos(window, nullptr, 0, 0, size->getWidth(), size->getHeight(),
                         SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        return CPluginView::onSize(size);
    }

    tresult PLUGIN_API canResize() override { return kResultTrue; }

    tresult PLUGIN_API checkSizeConstraint(ViewRect* r) override {
        if(!r)return kInvalidArgument;
        r->right=r->left+std::clamp(r->getWidth(),840,1984);
        r->bottom=r->top+int(std::round(double(r->getWidth())*height/width));
        return kResultTrue;
    }
private:
    static LRESULT CALLBACK dispatch(HWND hwnd, UINT message, WPARAM w, LPARAM l)
    {
        if (message == WM_NCCREATE) {
            auto* editor = static_cast<Editor*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(editor));
            editor->window = hwnd;
        }
        auto* editor = reinterpret_cast<Editor*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        return editor ? editor->handle(hwnd, message, w, l) : DefWindowProcW(hwnd, message, w, l);
    }
    void close()
    {
        endDrag();
        if (window) { KillTimer(window,1); DestroyWindow(window); }
        if (instance) { UnregisterClassW(windowClass,instance); instance=nullptr; }
        layer.reset();
        layerPixels.clear();
        framePixels.clear();
        if (graphicsToken) { GdiplusShutdown(graphicsToken); graphicsToken=0; }
    }
    static double seconds() {
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    float sx() const { return float(rect.getWidth())/width; }

    float sy() const {return float(rect.getHeight())/height;}
    void sync(){
        if(zero!=controller->isZeroLatency()){zero=controller->isZeroLatency();dirty=true;}
        for(int i=0;i<parameterCount;i++){
            double n=controller->getParamNormalized(i);
            if(v[i]!=n){v[i]=n;dirty=true;}
        }
    }
    void apply(int id,double n){
        if(!std::isfinite(n))return;
        v[id]=snap(id,std::clamp(n,0.,1.));
        controller->setParamNormalized(id,v[id]);
        controller->performEdit(id,v[id]);
        dirty=true; InvalidateRect(window,nullptr,FALSE);
    }
    void change(int id,double n){
        controller->beginEdit(id);apply(id,n);controller->endEdit(id);
    }
    void endDrag(){
        if(drag>=0){int id=drag;drag=-1;controller->endEdit(id);}
        if(window && GetCapture()==window)ReleaseCapture();
    }
    void finishType(bool accept){
        int id=typing;typing=-1;
        if(accept && id>=0 && !typed.empty()){
            wchar_t* end=nullptr;
            double val=std::wcstod(typed.c_str(),&end);
            if(end && !*end && std::isfinite(val))change(id,specs[id].norm(val));
        }
        typed.clear();dirty=true;
        if(window)InvalidateRect(window,nullptr,FALSE);
    }
    Zone hit(float x,float y)const{
        for(const auto& z:zones)if(z.bounds.Contains(x,y))return z;
        return {-1,-1,{}};
    }
    void tick(){
        sync();
        double t=seconds();
        auto m=controller->pollMeters();
        bool update=inMeter.update(m.input,t);
        update=outMeter.update(m.output,t)||update;
        if(m.input.vu>=0){lastGR=m.compression;lastBlock=t;}
        else if(t-lastBlock>.14)lastGR=0;
        update=needle.update(lastGR,t)||update;
        update=sumLight.update(m.summing,t,v[sumOn]>.5 && v[bypass]<.5)||update;
        update=ampLight.update(m.amplifier,t,v[ampOn]>.5 && v[bypass]<.5)||update;
        const double oldClip=clipLight.db;
        clipLight.update(m.reduction,t,v[clipOn]>.5 && v[bypass]<.5);
        update=update || oldClip!=clipLight.db;
        if(dirty||update)InvalidateRect(window,nullptr,FALSE);
    }
    LRESULT handle(HWND h,UINT msg,WPARAM w,LPARAM l){
        float x=GET_X_LPARAM(l)/sx(), y=GET_Y_LPARAM(l)/sy();
        switch(msg){
        case WM_TIMER: tick();return 0;
        case WM_ERASEBKGND:return 1;
        case WM_PAINT:{PAINTSTRUCT ps{};auto dc=BeginPaint(h,&ps);draw(dc);EndPaint(h,&ps);return 0;}
        case WM_PRINTCLIENT:draw(reinterpret_cast<HDC>(w));return 0;
        case WM_LBUTTONDBLCLK: case WM_LBUTTONDOWN: {
            SetFocus(h);finishType(true);endDrag();
            auto z=hit(x,y);int i=z.id;
            if(i<0)return 0;
            if(i==latencySwitch){
                if(msg==WM_LBUTTONDOWN)controller->toggleLatency();
                sync();dirty=true;InvalidateRect(window,nullptr,FALSE);
                return 0;
            }
            if(i==oversampling && controller->isZeroLatency())return 0;
            if(w&MK_CONTROL){change(i,defaults[i]);return 0;}
            if(z.choice>=0){change(i,specs[i].norm(z.choice));return 0;}
            if(specs[i].steps()==1){change(i,v[i]<.5);return 0;}
            if(msg==WM_LBUTTONDBLCLK){
                if(!specs[i].steps()){typing=i;dirty=true;}
                else change(i,defaults[i]);
                return 0;
            }
            drag=i;lastY=y;value=v[i];controller->beginEdit(i); SetCapture(h);return 0;
        }
        case WM_MOUSEMOVE:
            if(drag>=0){
                value=std::clamp(value+(lastY-y)/((w&MK_SHIFT)?1500.:165.),0.,1.);
                lastY=y;apply(drag,value);
            }else{
                int id=hit(x,y).id;
                if(hover!=id){hover=id;dirty=true;TRACKMOUSEEVENT ev{sizeof(ev),TME_LEAVE,h,0};TrackMouseEvent(&ev);}
            }
            return 0;
        case WM_MOUSELEAVE:hover=-1;dirty=true;return 0;
        case WM_LBUTTONUP: case WM_CAPTURECHANGED: endDrag();return 0;
        case WM_MOUSEWHEEL:{
            POINT p{GET_X_LPARAM(l),GET_Y_LPARAM(l)};ScreenToClient(h,&p);
            int id=hit(p.x/sx(),p.y/sy()).id;
            if(id>=0 && id<parameterCount && drag<0 && (id!=oversampling || !controller->isZeroLatency())){
                int steps=specs[id].steps();
                double inc=steps?1./steps:((w&MK_SHIFT)?.001:.01);
                change(id,v[id]+(GET_WHEEL_DELTA_WPARAM(w)>0?inc:-inc));
            }
            return 0;
        }
        case WM_RBUTTONDOWN:{
            int i=hit(x,y).id;
            if(i<0 || i>=parameterCount || (i==oversampling && controller->isZeroLatency()))return 0;
            const auto& spec=specs[i];
            const int count=int(spec.marks.empty()?spec.options.size():spec.marks.size());
            if(count<3 || i==sumHz || i==ampHz)return 0;
            HMENU menu=CreatePopupMenu();
            for(int j=0;j<count;j++){
                const double n=double(j)/(count-1);
                const auto label=spec.marks.empty()?wide(spec.options[j]):markedLabel(i,spec.marks[j]);
                AppendMenuW(menu,MF_STRING|(std::abs(v[i]-n)<1.e-6?MF_CHECKED:0),j+1,label.c_str());
            }
            POINT p{};GetCursorPos(&p);
            int r=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY,p.x,p.y,0,h,nullptr);
            DestroyMenu(menu);if(r)change(i,double(r-1)/(count-1));return 0;
        }
        case WM_KILLFOCUS:finishType(true);endDrag();return 0;
        case WM_GETDLGCODE:if(typing>=0)return DLGC_WANTALLKEYS;break;
        case WM_CHAR:
            if(typing>=0){
                if(w==13 || w==27)finishType(w==13);
                else if(w==8){if(!typed.empty())typed.pop_back();}
                else if(typed.size()<10 && ((w>='0'&&w<='9')||w=='-'||w=='.'||w=='+'))typed+=wchar_t(w);
                dirty=true;return 0;
            }break;
        case WM_NCDESTROY:SetWindowLongPtrW(h,GWLP_USERDATA,0);window=nullptr;break;
        }
        return DefWindowProcW(h,msg,w,l);
    }
    static constexpr float panelHeight=height-112,railMid=918,barTop=125,barEnd=height-69;
    float pitch() const { return (barEnd-barTop)/66; }
    static float railX(int stage) { return railMid+(stage?36:-36); }
    static float vuX(int stage) { return 280+161*stage; }
    static float vuAngle(double position) {
        return float(-30+60*std::clamp(position/LevelMeter::fullScale,0.,1.));
    }
    void vuFace(Art a,int stage) {
        const float cx=vuX(stage);
        a.box(cx-78,5,156,63,Color(8,11,17),Color(62,71,80),11);
        GraphicsPath face;
        roundedPath(face,cx-75,8,150,57,7);
        LinearGradientBrush paper(PointF(cx,8),PointF(cx,65),Color(248,227,186),Color(230,194,138));
        a.g.FillPath(&paper,&face);
        LinearGradientBrush inset(PointF(cx,7),PointF(cx,16),Color(105,55,33,12),Color(0,55,33,12));
        a.g.FillRectangle(&inset,cx-74,8.f,148.f,8.f);
        const Color ink(56,46,37),red(167,49,36);
        const float zeroAngle=vuAngle(1);
        RectF arc(cx-124,25,248,248);
        Pen normal(ink,1.2f),hot(red,2.6f);
        a.g.DrawArc(&normal,arc,240.f,30+zeroAngle);
        a.g.DrawArc(&hot,arc,270+zeroAngle,30-zeroAngle);
        for(int db:{-20,-15,-10,-7,-5,-4,-3,-2,-1,0,1,2,3}) {
            const bool major=db==-20 || db==-10 || db==-5 || db==-3 || db>=0;
            const float angle=vuAngle(gain(db))*float(pi/180);
            const float s=std::sin(angle),c=std::cos(angle),r=major?118.f:121.f;
            const auto color=db>=0?red:ink;
            a.line(cx+124*s,149-124*c,cx+r*s,149-r*c,color,major?1.3f:1.f);
            if(major) a.text(std::to_wstring(db),cx+132*s-10,149-132*c-7,20,14,9.5f,color,true);
        }
        a.text(stage?L"OUT":L"IN",cx-29,42,58,17,10.7f,ink,true);
        for(int sign:{-1,1}) a.line(cx+29*sign,50,cx+39*sign,50,fade(ink,100));
    }
    void railFace(Art a) {
        const float floor=barEnd,step=pitch();
        a.box(858,80,120,panelHeight,Color(18,24,32),Color(55,65,76),16);
        a.box(861,83,114,panelHeight-6,Color(12,15,19),Color(5,7,10),12);
        for(int stage:{0,1}) {
            const float x=railX(stage);
            a.text(stage?L"OUT":L"IN",x-17,88,34,20,12,white,true);
            for(int ch:{0,1}) {
                const float u=x+(ch?2:-14);
                a.text(ch?L"R":L"L",u-2,floor+3,16,16,10,dim,true);
                for(int i=0;i<66;++i) {
                    SolidBrush off(i<48?Color(43,26,27):i<60?Color(52,32,28):Color(54,22,28));
                    a.g.FillRectangle(&off,u,barTop+(65-i)*step+1,12.f,step-2);
                }
            }
        }
        a.text(L"dBFS",railMid-20,floor+13,40,20,10,dim,true);
        for(int db=-60;db<=6;db+=3) {
            const float y=barTop+(6-db)*step;
            const bool major=db%6==0;
            const Color ink=db>=0?Color(255,144,121):db>=-12?Color(239,199,131):Color(174,184,193);
            for(int sign:{-1,1})
                a.line(railMid+20*sign,y,railMid+(major?15:18)*sign,y,major?ink:muted);
            if(major) {
                Str sign=db<0?L"−":db>0?L"+":L"";
                a.text(sign+std::to_wstring(std::abs(db)),railMid-15,y-9,30,18,11,ink,true);
            }
        }
    }
    void stageMeters(Art a,int stage,const StageDisplay& m) {
        const float cx=vuX(stage),x=railX(stage),step=pitch();
        const float angle=vuAngle(m.vu)*float(pi/180);
        const float end=cx+85*std::tan(angle),tip=cx+125*std::sin(angle),y=149-125*std::cos(angle);
        a.line(end+1.6f,64,tip+1.6f,y+1,Color(80,50,33,14),2.3f);
        a.line(end,64,tip,y,Color(43,33,30),1.65f);
        auto lamp=[&](float u,float v) {
            if(m.over()) a.dot(u,v,5,Color(60,255,67,51),Color(35,255,67,51));
            a.dot(u,v,2.8f,m.over()?Color(255,70,54):Color(48,35,38),
                  m.over()?Color(255,184,149):Color(70,45,43));
        };
        lamp(cx+63,18);
        lamp(x+(stage?-19:19),98);
        SolidBrush ember(Color(225,89,63)),warm(Color(244,133,90)),hot(Color(255,69,67));
        SolidBrush shine(Color(75,255,242,199));
        auto segments=[](double db) { return int(std::ceil(std::clamp(db+60.,0.,66.))); };
        for(int ch:{0,1}) {
            const auto& p=ch?m.right:m.left;
            const float u=x+(ch?2:-14);
            const int count=segments(p.level);
            for(int i=0;i<count;++i) {
                const float top=barTop+(65-i)*step+1;
                a.g.FillRectangle(i<48?&ember:i<60?&warm:&hot,u,top,12.f,step-2);
                a.g.FillRectangle(&shine,u,top,12.f,.9f);
            }
            if(p.held>-60 && p.held>=p.level) {
                SolidBrush mark(p.held>0?Color(255,122,96):Color(255,221,176));
                a.g.FillRectangle(&mark,u,barTop+(66-segments(p.held))*step+1,12.f,2.6f);
            }
        }
    }
    // Keep the scale in the cached controls layer. The moving needle and
    // the engraved ticks use the same angular mapping and off-screen pivot.
    static constexpr float pivotX=812, pivotY=668, radiusGR=168, sweepGR=29;
    static float grAngle(double value) { return sweepGR*float(1.-2.*value); }
    static PointF grPoint(float angle,float radius) {
        float radians=float(angle*pi/180.);
        return {pivotX+radius*std::sin(radians),pivotY-radius*std::cos(radians)};
    }
    void grFace(Art a) {
        const bool on=v[compOn]>=.5 && v[bypass]<.5;
        a.box(710,480,204,64,Color(9,12,16),Color(62,72,83),11);
        GraphicsPath face;
        roundedPath(face,713,483,198,58,7);
        LinearGradientBrush paper(PointF(812,483),PointF(812,541),
            on?Color(255,236,191):Color(170,169,155),on?Color(247,212,151):Color(140,138,125));
        a.g.FillPath(&paper,&face);
        auto saved=a.g.Save();
        a.g.SetClip(&face);
        LinearGradientBrush inset(PointF(812,482),PointF(812,491),Color(115,55,33,12),Color(0,55,33,12));
        a.g.FillRectangle(&inset,713,483,198,7);
        const Color ink(48,39,32), red=on?Color(174,49,28):Color(116,58,43);
        const float knee=grAngle(ReductionMeter::deflection(10));
        RectF arc(pivotX-radiusGR,pivotY-radiusGR,2*radiusGR,2*radiusGR);
        Pen normal(ink,1.25f), hot(red,2.6f);
        a.g.DrawArc(&normal,arc,270+knee,sweepGR-knee);
        a.g.DrawArc(&hot,arc,270-sweepGR,knee+sweepGR);
        for (int half=0;half<=40;++half) {
            if (half>10 && half%2) continue;
            int db=half/2;
            bool major=half%2==0 && (db<=3 || db==5 || db==7 || db==10 || db==15 || db==20);
            float angle=grAngle(ReductionMeter::deflection(.5*half));
            auto outer=grPoint(angle,radiusGR), inner=grPoint(angle,radiusGR-(major?7.f:3.5f));
            Color c=db>=10?red:ink;
            a.line(outer.X,outer.Y,inner.X,inner.Y,c,major?1.6f:1.f);
            if (major) {
                auto pos=grPoint(angle,radiusGR+8);
                a.text(std::to_wstring(db),pos.X-10,pos.Y-7,20,14,10.5f,c,true);
            }
        }
        a.line(777,525,788,525,fade(ink,115));
        a.line(836,525,847,525,fade(ink,115));
        a.text(L"GR",790,515,44,19,11,ink,true);
        a.g.Restore(saved);
    }
    void grNeedle(Art a) {
        const float angle=grAngle(needle.position);
        const auto tip=grPoint(angle,radiusGR+1);
        const float x=pivotX+(pivotY-540)*std::tan(float(angle*pi/180.));
        float y=0;
        a.line(x+1.4f,540+y,tip.X+1.4f,tip.Y+1+y,Color(72,55,30,10),2.3f);
        a.line(x,540+y,tip.X,tip.Y+y,Color(37,31,29),1.8f);
    }
    void keyFace(Art a,float x,float y,float w,float h,bool active) {
        a.box(x,y,w,h,Color(7,9,12),Color(5,7,10),8);
        GraphicsPath face;
        roundedPath(face,x+1,y+1,w-2,h-2,6);
        LinearGradientBrush fill(PointF(x,y),PointF(x,y+h),
            active?Color(85,65,45):Color(54,60,70),
            active?Color(49,39,32):Color(32,38,46));
        a.g.FillPath(&fill,&face);
        Pen edge(active?Color(154,108,60):Color(65,73,85));
        a.g.DrawPath(&edge,&face);
        a.line(x+4,y+2,x+w-4,y+2,active?Color(144,102,61):Color(88,94,101));
        a.line(x+4,y+h-2,x+w-4,y+h-2,active?Color(154,108,60):Color(21,23,27));
        if(active) a.line(x+w*.36f,y+h-3,x+w*.64f,y+h-3,Color(231,163,88),1.6f);
    }
    Color keyText(bool active) const {
        return active?Color(255,214,156):Color(205,210,219);
    }
    void dial(Art a,float x,float y,float r,int id,Color tint) {
        const float angle=float(v[id])*270;
        const float start=
            (specs[id].low<0 && specs[id].high>0 ? float(specs[id].norm(0))*270:0);
        auto spoke=[&](float deg,float from,float to,Color color,float w) {
            float dx=float(std::cos((135+deg)*pi/180)),dy=float(std::sin((135+deg)*pi/180));
            a.line(x+from*dx,y+from*dy,x+to*dx,y+to*dy,color,w);
        };
        auto disc=[&](float radius,Color hi,Color lo) {
            LinearGradientBrush b(PointF(x-radius*.4f,y-radius),PointF(x+radius*.4f,y+radius),hi,lo);
            a.g.FillEllipse(&b,x-radius,y-radius,radius*2,radius*2);
        };
        const Color ink(11,12,14), ivory(255,240,203), porcelain(255,250,232);
        auto arc=[&](float f,float from,float to,Color c,float w) {
            Pen p(c,w);
            const float R=f*r;
            p.SetLineCap(LineCapRound,LineCapRound,DashCapRound);
            if (std::abs(to-from)>.1f)
                a.g.DrawArc(&p,RectF(x-R,y-R,R*2,R*2),135.f+from,to-from);
        };
        auto slot=[&](float from,float to,float w,Color c) {
            const float rad=(135+angle)*float(pi/180.);
            const float X=cosf(rad)*r,Y=sinf(rad)*r;
            Pen p(c,w);
            a.g.DrawLine(&p,x+from*X,y+from*Y,x+to*X,y+to*Y);
        };
        a.dot(x,y+r*.10f,r*.90f,Color(142,0,0,0),Color(61,0,0,0),r*.11f);
        disc(r*.923f,ink,Color(62,64,65));
        disc(r*.895f,Color(9,9,11),Color(3,4,6));
        disc(r*.838f,Color(93,95,98),Color(22,23,25));
        disc(r*.808f,Color(49,51,55),Color(10,11,13));
        disc(.764f*r,Color(113,115,117),Color(6,7,8));
        disc(.727f*r,Color(55,57,59),Color(24,25,27));
        arc(.655f,0.f,359.94f,fade(ink,110),.85f);
        arc(.622f,130.f,308.f,fade(porcelain,16),.86f);
        slot(.164f,.855f,.165f*r,ink);
        slot(.19f,.84f,.11f*r,ivory);
        const int ticks=specs[id].marks.empty() || id==sumHz || id==ampHz
            ?specs[id].steps():int(specs[id].marks.size())-1;
        if(ticks>1){
            for(int i=0;i<=ticks;i++)spoke(270.f*i/ticks,r+1,r+4,ivory,1.2f);
        }else spoke(135,r+1,r+3,ivory,1.1f);
        arc(.98f,0,270,Color(69,74,79),1.6f);
        arc(.98f,start,angle,tint,r*.035f+1.32f);
    }

    static Str markedLabel(int id,double a){
        if(id==sumGain || id==ampGain)
            return (a>=.05?L"+":L"")+num(std::abs(a)<.05?0.:a)+L" dB";
        Str text=num(a,id==dundasbus::release?1:2);
        while(text.back()==L'0')text.pop_back();
        if(text.back()==L'.')text.pop_back();
        return text+(id==ratio?L":1":L" ms");
    }
    Str readout(int id)const{
        if(typing==id)return typed+L"|";
        const auto& s=specs[id];
        double a=plain(id,v[id]);
        if(s.steps())return wide(s.options[int(a)]);
        if(id==sumHz || id==ampHz)
            return a>=1000?num(a/1000,2)+L" kHz":num(a,0)+L" Hz";
        if(!s.marks.empty())return markedLabel(id,a);
        if(id==scHP && a<.5)return L"Off";
        return (a>.049 && s.low<0?L"+":L"")+num(a,id==scHP||s.unit=="%"?0:1)+L" "+wide(s.unit);
    }
    void knob(Art a,int id,float x,float y,const Str& label,Color tint){
        a.text(label,x-46,y-55,92,20,12.5f,dim,true);
        dial(a,x,y,27,id,tint);
        a.text(readout(id),x-46,y+32,92,20,12.5f,typing==id?white:tint,true);
        zones.push_back({id,-1,{x-45,y-55,90,108}});
    }
    void section(Art a,int id,float x,float w,const Str& label,Color tint){
        bool active=v[id]>.5 && v[bypass]<.5;
        a.box(x,80,w,panelHeight,panel,edge,16);
        a.line(x+12,80,x+w-12,80,active?tint:muted,2);
        constexpr float y=121.f;
        a.power(x+21,y,active?tint:muted);
        a.text(label,x+36,y-15,w-40,29,14,active?white:dim,true,false);
        zones.push_back({id,-1,{x+3,83,std::min(w-6,155.f),id==sumOn?52.f:66.f}});
    }
    void grTransform(Art a,bool face){
        auto state=a.g.Save();
        a.g.TranslateTransform(-374,-390);
        if(face)grFace(a);else grNeedle(a);
        a.g.Restore(state);
    }
    void header(Art a) {
        for (int i=0;i<3;++i) {
            float y=28.f+i*8;
            Pen p(i==1?mint:fade(mint,175),3.3f);
            p.SetLineCap(LineCapRound,LineCapRound,DashCapRound);
            a.g.DrawBezier(&p,21.f,y+3,33.f,y-16,41.f,y+14,55.f,y-5);
        }
        a.text(L"DundasBus",65,7,140,33,23,white,true,false);
        a.text(L"D U N D A S   D S P",68,37,132,20,10,dim,true,false);
        vuFace(a,0);
        vuFace(a,1);
        railFace(a);

        a.text(L"OVERSAMPLING",525,6,96,20,10.5f,zero?muted:dim,true);
        for(int i=0;i<3;i++){
            float x=526+32*i;
            bool active=zero?i==0:plain(oversampling,v[oversampling])==i;
            keyFace(a,x,29,30,30,active);
            a.text(i==0?(zero?L"1×":L"Off"):i==1?L"2×":L"4×",x,29,30,30,11.5f,
                   zero?(active?mint:muted):keyText(active),true);
            if(!zero)zones.push_back({oversampling,i,{x,29,30,30}});
        }
        a.box(625,29,87,30,zero?fade(mint,36):panel,zero?fade(mint,150):edge,8);
        a.text(L"Zero Latency",625,29,87,30,11.5f,zero?mint:dim,true);
        zones.push_back({latencySwitch,-1,{625,29,87,30}});
        dial(a,742,36,21,outputTrim,mint);
        a.text(L"Output",775,12,86,22,12.5f,dim,true,false);
        a.text(readout(outputTrim),775,35,86,22,12.5f,mint,true,false);
        zones.push_back({outputTrim,-1,{715,6,145,60}});
        a.dot(918,36,21,panel,edge);
        auto save=a.g.Save();a.g.TranslateTransform(918,36);a.g.ScaleTransform(1.45f,1.45f);
        a.power(0,0,v[bypass]>.5?salmon:mint);a.g.Restore(save);
        zones.push_back({bypass,-1,{890,10,56,52}});
    }
    void saturationControls(Art a,float x,bool amp,Color tint){
        auto compact=[&](int id,float y,const Str& label,Color colour){
            a.text(label,x-56,y-49,112,19,12.5f,dim,true);
            dial(a,x,y,24,id,colour);
            a.text(readout(id),x-56,y+25,112,19,12,typing==id?white:colour,true);
            zones.push_back({id,-1,{x-56,y-49,112,94}});
        };
        if(amp)compact(ampDrive,199,L"Drive",tint);
        else {
            for(int i=0;i<2;i++){
                const float left=x-56+i*57;
                const bool active=plain(sumMode,v[sumMode])==i;
                keyFace(a,left,135,55,23,active);
                a.text(i?L"Clip":L"Cubic",left,135,55,23,11.5f,keyText(active),true);
                zones.push_back({sumMode,i,{left,135,55,23}});
            }
            a.text(L"Input",x-56,159,112,19,12.5f,dim,true);
            dial(a,x,204,21,inputTrim,mint);
            a.text(readout(inputTrim),x-56,226,112,19,12,typing==inputTrim?white:mint,true);
            zones.push_back({inputTrim,-1,{x-56,159,112,87}});
        }
        compact(amp?bias:sumDrive,296,amp?L"Bias":L"Drive",tint);
        const int toggle=amp?ampEmph:sumEmph;
        const bool on=v[toggle]>.5;
        // The whole heading toggles this stage's shelves without moving either knob.
        const Color accent=on?tint:muted;
        a.line(x-56,347,x+56,347,edge);
        a.power(x-40,364,accent);
        a.text(L"Emphasis",x-29,353,72,22,12,hover==toggle?white:on?dim:muted,true);
        zones.push_back({toggle,-1,{x-62,346,124,30}});
        auto emphasisKnob=[&](int id,float cx,const Str& label){
            a.text(label,cx-31,376,62,18,11,on?dim:muted,true);
            dial(a,cx,414,16,id,accent);
            a.text(readout(id),cx-32,435,64,19,11,typing==id?white:accent,true);
            zones.push_back({id,-1,{cx-31,376,62,81}});
        };
        emphasisKnob(amp?ampHz:sumHz,x-32,L"Freq");
        emphasisKnob(amp?ampGain:sumGain,x+32,L"Gain");
    }
    void paintControls(Art a){
        zones.clear();header(a);
        section(a,sumOn,16,138,L"Summing",gold);
        section(a,compOn,164,388,L"Compressor",ice);
        section(a,ampOn,562,138,L"Amplifier",lilac);
        section(a,clipOn,710,138,L"Clipper",salmon);
        grTransform(a,true);
        saturationControls(a,85,false,gold);
        knob(a,threshold,218,232,L"Threshold",ice);
        knob(a,ratio,311,232,L"Ratio",ice);
        knob(a,attack,404,232,L"Attack",ice);
        knob(a,dundasbus::release,497,232,L"Release",ice);
        knob(a,knee,218,382,L"Knee",ice);
        knob(a,scHP,311,382,L"SC HPF",ice);
        knob(a,makeup,404,382,L"Makeup",ice);
        knob(a,mix,497,382,L"Mix",ice);
        saturationControls(a,631,true,lilac);
        auto clipTint=v[clipOn]>.5?salmon:muted;
        knob(a,ceiling,779,232,L"Threshold",clipTint);
        knob(a,widthPct,779,382,L"Knee",clipTint);
        static constexpr const wchar_t* help[]={
            L"Power switches between the full chain and the latency-matched input.",
            L"Input trim feeds all four stages and stays active when Summing is off.",
            L"Summing LED shows peak rounding. Yellow at 1 dB, orange at 3 dB, red at 6 dB.",
            L"Drive the selected Summing curve. At 0 dB Drive the internal threshold is −1 dBFS.",
            L"Switch the stereo-linked compressor in or out.",
            L"Lower the threshold until the GR meter moves 1–3 dB on louder passages.",
            L"Drag from 1:1 to 10:1 or type a ratio. Right-click for classic settings.",
            L"Longer attacks let more of the initial transient through. Right-click for a menu.",
            L"Release from 20 to 1000 ms. Short hits recover faster than sustained audio.",
            L"Set the transition width around the threshold. 0 dB gives a hard knee.",
            L"Filter bass out of the detector. Turn fully down for Off.",
            L"Add gain to the compressed signal before the parallel blend and amplifier.",
            L"Blend compression only. Both paths pass through the amplifier and clipper.",
            L"Amplifier LED shows peak rounding. Yellow at 1 dB, orange at 3 dB, red at 6 dB.",
            L"Drive the Tanh curve. An inverse trim compensates the input gain.",
            L"", // Retired HF Lift
            L"Clipper LED shows peak reduction. Yellow at 1 dB, orange at 3 dB, red at 6 dB.",
            L"Sample ceiling before Output. Positive trim and inter-sample peaks can exceed this level.",
            L"0% is hard clipping. 25% matches DundaStrip Soft.",
            L"Clean output trim after the clipper. Positive gain can exceed the clip threshold.",
            L"Oversample all three nonlinear stages. Normal mode uses 60 samples of delay.",
            L"", // Retired tube balance
            L"Bias reduces positive headroom and adds even harmonics. 0% keeps both halves symmetrical.",
            L"Click Emphasis to bypass both Summing shelves. The knobs keep their settings.",
            L"Summing emphasis frequency. Drag to adjust or double-click to type in Hz.",
            L"Summing emphasis from −24 to +24 dB. Right-click for values or Ctrl-click for flat.",
            L"Click Emphasis to bypass both Amplifier shelves. The knobs keep their settings.",
            L"Amplifier emphasis frequency. Drag to adjust or double-click to type in Hz.",
            L"Amplifier emphasis from −24 to +24 dB. Right-click for values or Ctrl-click for flat.",
            L"Cubic rounds peaks gradually. Clip shaves transients before compression with a fixed 10% knee."
        };
        static_assert(sizeof(help)/sizeof(*help)==parameterCount);
        int tip=typing>=0?typing:drag>=0?drag:hover;
        const wchar_t* latencyHelp=zero?L"Zero Latency uses 1× for playback and export. Click to restore the saved oversampling setting."
                                       :L"Zero added delay and 1× processing. Switch while stopped to update host compensation.";
        a.text(tip==latencySwitch?latencyHelp:tip>=0&&tip<parameterCount?help[tip]:
               L"Drag to adjust. Shift for fine tuning, Ctrl-click to reset, double-click to enter a value.",
               18,height-29,824,26,11.8f,dim,false,false);
        a.text(L"DundasBus   0.6.1",841,height-29,142,26,11.5f,muted,true);
    }
    void saturationLED(Art a,float x,int id,const SaturationLight& lamp){
        const int band=v[id]>.5 && v[bypass]<.5?lamp.band():0;
        const Color shades[]={field,Color(76,224,129),Color(249,224,91),Color(255,159,55),Color(255,83,77)};
        const auto led=shades[band];
        if(band){
            a.dot(x,121,10,fade(led,20),fade(led,14));
            a.dot(x,121,7,fade(led,65),fade(led,55));
        }
        a.dot(x,121,4.5f,led,band?fade(white,95):muted);
    }
    void draw(HDC dc)
    {
        RECT rc{};
        GetClientRect(window,&rc);
        int w=rc.right,h=rc.bottom;
        if (w<=0 || h<=0) return;
        if (!layer || layer->GetWidth()!=unsigned(w) || layer->GetHeight()!=unsigned(h)) {
            layer.reset();
            layerPixels.resize(size_t(w)*h);
            framePixels.resize(size_t(w)*h);
            layer=std::make_unique<Bitmap>(w,h,4*w,PixelFormat32bppPARGB,
                                           reinterpret_cast<BYTE*>(layerPixels.data()));
            dirty=true;
        }
        auto configure=[&](Graphics& g) {
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
            g.ScaleTransform(sx(),sy());
        };
        if (dirty) {
            Graphics g(layer.get());
            g.Clear(back);
            configure(g);
            paintControls({g});

            dirty=false;
        }
        std::memcpy(framePixels.data(),layerPixels.data(),size_t(w)*h*4);
        {
            Bitmap frame(w,h,w*4,PixelFormat32bppPARGB,reinterpret_cast<BYTE*>(framePixels.data()));
            Graphics g(&frame);configure(g);
            Art a{g};
            stageMeters(a,0,inMeter);stageMeters(a,1,outMeter);grTransform(a,false);
            saturationLED(a,135,sumOn,sumLight);
            saturationLED(a,681,ampOn,ampLight);
            saturationLED(a,829,clipOn,clipLight);
            if(v[clipOn]>.5 && v[bypass]<.5)
                a.text(num(clipLight.db)+L" dB",746,135,90,18,10.5f,clipLight.band()?white:dim,true,false);
        }
        BITMAPINFO info{};
        auto& header=info.bmiHeader;
        header.biSize=sizeof(header);
        header.biWidth=w;
        header.biHeight=-h;
        header.biPlanes=1;
        header.biBitCount=32;
        SetDIBitsToDevice(dc,0,0,w,h,0,0,0,h,framePixels.data(),&info,DIB_RGB_COLORS);
    }

    std::vector<unsigned> layerPixels,framePixels;
    std::unique_ptr<Bitmap> layer;
    IPtr<Controller> controller;
    HMODULE instance=nullptr;
    HWND window=nullptr;
    ULONG_PTR graphicsToken=0;

    bool dirty=true,zero=false;
    Values v=defaults;
    std::vector<Zone> zones;
    StageDisplay inMeter,outMeter;
    SaturationLight sumLight,ampLight,clipLight;
    ReductionMeter needle;
    int drag=-1,typing=-1,hover=-1;
    Str typed;
    double lastY=0,value=0,lastBlock=0,lastGR=0;
};
}
IPlugView* PLUGIN_API Controller::createView(FIDString type)
{
    return type && std::strcmp(type, ViewType::kEditor) == 0 ? new Editor(this) : nullptr;
}

} // namespace dundasbus


