#include "hle.hpp"
#include "software_d3d9.hpp"
#include <android/native_window_jni.h>
#include <jni.h>
#include <iostream>
#include <cstdlib>
#include <fcntl.h>
#include <unistd.h>
namespace {
struct Window final : cars::hle::WindowBackend {
    ANativeWindow* native;
    bool live=false;
    unsigned width=0,height=0;
    Window(ANativeWindow* w):native(w){}
    ~Window() override {ANativeWindow_release(native);}
    void* create(const char* title,int,int,int w,int h) override {
        if(live)throw std::runtime_error("Only one Android guest window supported");
        live=true;
        std::cerr<<"[WINDOW] Android surface "<<title<<" requested "<<w<<"x"<<h<<"\n";
        return native;
    }
    void pump() override {}
    void destroy(void*) override {live=false;}
};
bool post(const std::uint32_t* src,unsigned width,unsigned height,void* context){
    auto& w=*static_cast<Window*>(context);
    if(!width||!height||width>2048||height>2048)return false;
    if(w.width!=width||w.height!=height){
        if(ANativeWindow_setBuffersGeometry(w.native,width,height,WINDOW_FORMAT_RGBA_8888)!=0)return false;
        w.width=width;w.height=height;
    }
    ANativeWindow_Buffer dst{};
    if(ANativeWindow_lock(w.native,&dst,nullptr)!=0)return false;
    if(dst.width!=int(width)||dst.height!=int(height)||dst.format!=WINDOW_FORMAT_RGBA_8888||!dst.bits||dst.stride<dst.width){
        ANativeWindow_unlockAndPost(w.native);return false;
    }
    for(unsigned y=0;y<height;++y){
        auto* row=static_cast<std::uint8_t*>(dst.bits)+std::size_t(y)*dst.stride*4;
        for(unsigned x=0;x<width;++x){
            const auto color=src[y*width+x];
            row[4*x]=color>>16;row[4*x+1]=color>>8;row[4*x+2]=color;row[4*x+3]=255;
        }
    }
    return ANativeWindow_unlockAndPost(w.native)==0;
}
std::string utf(JNIEnv* env,jstring str){
    if(!str)throw std::runtime_error("caminho ausente");const char* v=env->GetStringUTFChars(str,nullptr);
    if(!v)throw std::runtime_error("caminho JNI inválido");std::string s(v);env->ReleaseStringUTFChars(str,v);return s;
}
struct Log {
    int old=-1;
    explicit Log(const std::string& file){
        int fd=open(file.c_str(),O_WRONLY|O_APPEND|O_CREAT|O_CLOEXEC,0600);
        if(fd<0)throw std::runtime_error("log open failed");
        old=dup(STDERR_FILENO);if(old<0||dup2(fd,STDERR_FILENO)<0){close(fd);if(old>=0)close(old);throw std::runtime_error("log redirect failed");}
        close(fd);setvbuf(stderr,nullptr,_IONBF,0);
    }
    ~Log(){std::cerr.flush();std::fflush(stderr);dup2(old,STDERR_FILENO);close(old);}
};
}
extern "C" JNIEXPORT jstring JNICALL
Java_org_contatg_carsrecomp_carsprobe_ProbeActivity_runProbe(JNIEnv* env,jobject,jstring input,jstring log,jobject surface) {
    try{
        auto path=utf(env,input);Log capture(utf(env,log));
        setenv("CARS_TRACE","1",1);setenv("CARS_CPU_UNICORN","1",1);
        auto* native=ANativeWindow_fromSurface(env,surface);
        if(!native)throw std::runtime_error("Android surface unavailable");
        Window window(native);
        cars::software::set_present(post,&window);
        struct ResetPresent{~ResetPresent(){cars::software::set_present(nullptr,nullptr);}} reset;
        std::cerr<<"[GRAPHICS] limited software D3D9 backend (not Vulkan)\n";
        const int rc=cars::hle::run_guest(path.c_str(),"",window);
        std::cerr<<"\n[EXIT] "<<rc<<"\n";return env->NewStringUTF(("Código de saída: "+std::to_string(rc)+"; exporte o diagnóstico no launcher.").c_str());
    }catch(const std::exception& e){return env->NewStringUTF(e.what());}
}
