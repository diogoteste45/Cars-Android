#include "hle.hpp"
#include <jni.h>
#include <sstream>
#include <iostream>
#include <cstdlib>

namespace {
struct Window final : cars::hle::WindowBackend {
    void* create(const char*,int,int,int,int) override {
        throw std::runtime_error("Janela do Cars alcançada; esta sonda não inclui renderização do jogo");
    }
    void pump() override {}
    void destroy(void*) override {}
};
struct Capture {
    std::ostringstream text;
    std::streambuf* previous=std::cerr.rdbuf(text.rdbuf());
    ~Capture() {std::cerr.rdbuf(previous);}
};
}
extern "C" JNIEXPORT jstring JNICALL
Java_org_contatg_carsrecomp_carsprobe_ProbeActivity_runProbe(JNIEnv* env,jobject,jstring input) {
    const char* utf=env->GetStringUTFChars(input,nullptr);
    if(!utf) return nullptr;
    const std::string path=utf; env->ReleaseStringUTFChars(input,utf);
    Capture capture;
    try {
        setenv("CARS_TRACE","1",1);
        setenv("CARS_WINMAIN_VA","0x59D7D0",1);
        setenv("CARS_WINMAIN_CALLSITE","0x691068",1);
        Window window;
        const int result=cars::hle::run_guest(path.c_str(),"",window);
        capture.text<<"\nCódigo de saída: "<<result<<"\n";
    } catch(const std::exception& e) {capture.text<<"\nFalha: "<<e.what()<<"\n";}
    const auto text=capture.text.str();
    // A fronteira JNI usa UTF-8 modificado; os logs aqui são ASCII/UTF-8 simples.
    return env->NewStringUTF(text.c_str());
}
