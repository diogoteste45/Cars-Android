#include "hle.hpp"
#include <jni.h>
#include <iostream>
#include <cstdlib>
#include <fcntl.h>
#include <unistd.h>
namespace {
struct Window final : cars::hle::WindowBackend {
    void* create(const char*,int,int,int,int) override {throw std::runtime_error("Janela alcançada; renderização ainda não integrada");}
    void pump() override {}
    void destroy(void*) override {}
};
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
Java_org_contatg_carsrecomp_carsprobe_ProbeActivity_runProbe(JNIEnv* env,jobject,jstring input,jstring log) {
    try{
        auto path=utf(env,input);Log capture(utf(env,log));
        setenv("CARS_TRACE","1",1);setenv("CARS_CPU_UNICORN","1",1);
        Window window;const int rc=cars::hle::run_guest(path.c_str(),"",window);
        std::cerr<<"\n[EXIT] "<<rc<<"\n";return env->NewStringUTF(("Código de saída: "+std::to_string(rc)+"; exporte o diagnóstico no launcher.").c_str());
    }catch(const std::exception& e){return env->NewStringUTF(e.what());}
}
