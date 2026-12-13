// Included in hle_win32.cpp inside its private namespace.
// DirectSound PE32 COM bridge to an AAudio or SDL stereo output stream.
// Audio callback never accesses guest memory; Lock/Unlock publishes PCM.
constexpr u32 ds_invalid=0x80070057u,ds_unsupported=0x80004001u,ds_nointerface=0x80004002u,
 ds_nodriver=0x88780078u,ds_oom=0x8007000eu,ds_badformat=0x88780064u,ds_badcall=0x88780032u,
 ds_control=0x8878001eu,ds_lost=0x88780096u;
struct SoundFormat {
    u32 rate=44100,channels=2,bits=16;
    u32 align()const{return channels*(bits/8);}
};
constexpr u32 ds_notify_cap=0x100u,ds_notify_stop=0xffffffffu;
struct SoundNotification {
    u32 offset;
    std::shared_ptr<Runtime::SyncObject> event;
};
struct SoundObject {
    bool buffer=false,primary=false,playing=false,loop=false,locked=false,listener=false;
    bool notify=false;
    u32 parent=0,listener_handle=0,notify_handle=0;
    std::vector<SoundNotification> notifications;
    void signal_stop(){
        for(const auto& n:notifications)if(n.offset==ds_notify_stop)n.event->signal_audio();
    }
    void signal_positions(double first,double end){
        const double bytes=pcm.size();
        for(const auto& n:notifications){
            if(n.offset==ds_notify_stop)continue;
            double offset=n.offset;
            if(loop&&offset<first)offset+=bytes*std::ceil((first-offset)/bytes);
            if(offset>=first&&offset<end)n.event->signal_audio();
        }
    }
    u32 refs=1,flags=0,shadow=0,lock_offset=0,lock_first=0,lock_second=0,cooperative=1,frequency=44100;
    SoundFormat fmt;
    std::vector<std::uint8_t> pcm;
    double frame=0;
    std::uint64_t locks_since_report=0,unlocks_since_report=0,bytes_written=0,identical_bytes=0,wraps=0;
    std::chrono::steady_clock::time_point last_unlock{},last_report{};
    int volume=0,pan=0;
    float left=1,right=1;
    void gains(){
        const float v=std::pow(10.f,volume/2000.f);
        left=v*std::pow(10.f,-std::max(0,pan)/2000.f);
        right=v*std::pow(10.f,std::min(0,pan)/2000.f);
    }
};
struct SoundState {
    std::mutex mutex;
    std::map<u32,SoundObject> objects;
#if defined(__ANDROID__)
    AAudioStream* stream=nullptr;
#else
    SDL_AudioDeviceID device=0;
    bool audio_initialized=false;
#endif
    std::atomic<bool> failed{false};
    std::atomic<std::uint64_t> missed_callbacks{0};
    u32 factory_vt=0,buffer_vt=0,listener_vt=0,notify_vt=0,rate=48000;
    // DS3DLISTENER: position, velocity, front, top, distance, rolloff, doppler.
    std::array<float,15> listener_params{0,0,0,0,0,0,0,0,1,0,1,0,1,1,1};
    std::array<float,15> listener_pending=listener_params;
    float master_gain=1;
    ~SoundState(){
#if defined(__ANDROID__)
        if(stream){AAudioStream_requestStop(stream);AAudioStream_close(stream);}
#else
        if(device)SDL_CloseAudioDevice(device);
        if(audio_initialized)SDL_QuitSubSystem(SDL_INIT_AUDIO);
#endif
    }
    static void mix_pcm(void* user,void* output,int32_t count){
        auto& self=*static_cast<SoundState*>(user);
        auto* out=static_cast<int16_t*>(output);
        std::fill_n(out,size_t(count)*2,0);
        std::unique_lock guard(self.mutex,std::try_to_lock);
        if(!guard.owns_lock()||self.failed.load()){self.missed_callbacks.fetch_add(1,std::memory_order_relaxed);return;}
        // Gather active voices once per callback instead of visiting every
        // loaded but stopped sample for every output frame.
        struct Voice { SoundObject* object; double frame; std::uint64_t wraps; };
        std::array<Voice,1024> active{};size_t voices=0;
        for(auto& [id,o]:self.objects){
            (void)id;
            if(o.buffer&&!o.primary&&o.playing&&!o.pcm.empty()&&voices<active.size())active[voices++]={&o,o.frame,o.wraps};
        }
        if(!voices)return;
        for(int32_t i=0;i<count;++i){
            float left=0,right=0;
            for(size_t voice=0;voice<voices;++voice){
                auto& o=*active[voice].object;if(!o.playing)continue;
                const auto frames=o.pcm.size()/o.fmt.align();
                if(o.frame>=frames){
                    if(!o.loop){o.playing=false;o.frame=0;continue;}
                    o.wraps+=static_cast<std::uint64_t>(o.frame/frames);
                    o.frame=std::fmod(o.frame,double(frames));
                }
                const auto pos=size_t(o.frame)*o.fmt.align();
                auto sample=[&](u32 ch)->float{
                    auto p=pos+ch*(o.fmt.bits/8);
                    if(o.fmt.bits==8)return (int(o.pcm[p])-128)*256.f;
                    const auto v=uint16_t(o.pcm[p])|(uint16_t(o.pcm[p+1])<<8);
                    return float(static_cast<int16_t>(v));
                };
                left+=sample(0)*o.left;right+=sample(o.fmt.channels-1)*o.right;
                o.frame+=double(o.frequency)/self.rate;
            }
            out[2*i]=static_cast<int16_t>(std::clamp(left*self.master_gain,-32768.f,32767.f));
            out[2*i+1]=static_cast<int16_t>(std::clamp(right*self.master_gain,-32768.f,32767.f));
        }
        for(size_t voice=0;voice<voices;++voice){
            const auto& v=active[voice];auto& o=*v.object;
            if(o.notifications.empty())continue;
            const auto align=o.fmt.align();
            const double end=o.playing?o.frame*align+(o.wraps-v.wraps)*double(o.pcm.size()):double(o.pcm.size());
            o.signal_positions(v.frame*align,end);
            if(!o.playing)o.signal_stop();
        }
    }
#if defined(__ANDROID__)
    static aaudio_data_callback_result_t mix(AAudioStream*,void* user,void* output,int32_t count){
        mix_pcm(user,output,count);
        return AAUDIO_CALLBACK_RESULT_CONTINUE;
    }
    static void error(AAudioStream*,void* user,aaudio_result_t){
        static_cast<SoundState*>(user)->failed.store(true);
    }
    bool open(){
        AAudioStreamBuilder* builder=nullptr;
        if(AAudio_createStreamBuilder(&builder)!=AAUDIO_OK)return false;
        AAudioStreamBuilder_setDirection(builder,AAUDIO_DIRECTION_OUTPUT);
        AAudioStreamBuilder_setSharingMode(builder,AAUDIO_SHARING_MODE_SHARED);
        AAudioStreamBuilder_setPerformanceMode(builder,AAUDIO_PERFORMANCE_MODE_NONE);
        AAudioStreamBuilder_setFormat(builder,AAUDIO_FORMAT_PCM_I16);
        AAudioStreamBuilder_setChannelCount(builder,2);
        AAudioStreamBuilder_setUsage(builder,AAUDIO_USAGE_GAME);
        AAudioStreamBuilder_setDataCallback(builder,mix,this);
        AAudioStreamBuilder_setErrorCallback(builder,error,this);
        auto result=AAudioStreamBuilder_openStream(builder,&stream);
        AAudioStreamBuilder_delete(builder);
        if(result!=AAUDIO_OK||!stream){std::cerr<<"[DSOUND] AAudio open result="<<result<<"\n";return false;}
        if(AAudioStream_getFormat(stream)!=AAUDIO_FORMAT_PCM_I16||AAudioStream_getChannelCount(stream)!=2)return false;
        rate=AAudioStream_getSampleRate(stream);
        if(!rate)return false;
        result=AAudioStream_requestStart(stream);
        std::cerr<<"[DSOUND] AAudio start result="<<result<<" rate="<<rate<<" stereo PCM16\n";
        return result==AAUDIO_OK;
    }
#else
    static void sdl_mix(void* user,Uint8* output,int len){
        if(len<=0)return;
        std::memset(output,0,static_cast<size_t>(len));
        mix_pcm(user,output,len/4);
    }
    bool open(){
        if(SDL_InitSubSystem(SDL_INIT_AUDIO)!=0){
            std::cerr<<"[DSOUND] SDL audio init failed: "<<SDL_GetError()<<'\n';return false;
        }
        audio_initialized=true;
        SDL_AudioSpec wanted{},obtained{};
        wanted.freq=48000;wanted.format=AUDIO_S16SYS;wanted.channels=2;
        wanted.samples=1024;wanted.callback=sdl_mix;wanted.userdata=this;
        device=SDL_OpenAudioDevice(nullptr,0,&wanted,&obtained,SDL_AUDIO_ALLOW_FREQUENCY_CHANGE);
        if(!device){std::cerr<<"[DSOUND] SDL audio open failed: "<<SDL_GetError()<<'\n';return false;}
        if(obtained.format!=AUDIO_S16SYS||obtained.channels!=2||obtained.freq<=0)return false;
        rate=static_cast<u32>(obtained.freq);
        SDL_PauseAudioDevice(device,0);
        const char* driver=SDL_GetCurrentAudioDriver();
        std::cerr<<"[DSOUND] SDL audio started driver="<<(driver?driver:"unknown")<<" rate="<<rate<<" stereo PCM16\n";
        return true;
    }
#endif
};
SoundState& ds_state(){return *static_cast<SoundState*>(rt().sound_state.get());}
SoundObject& ds_obj(X86Context& c,std::uint8_t* b){return ds_state().objects.at(arg(c,b,0));}
bool ds_format(std::uint8_t* b,u32 p,SoundFormat& f){
    if(!valid_buffer(p,16)||cars_load_n(b,p,2)!=1)return false;
    f.channels=cars_load_n(b,p+2,2);f.rate=cars_load32(b,p+4);f.bits=cars_load_n(b,p+14,2);
    return (f.channels==1||f.channels==2)&&(f.bits==8||f.bits==16)&&f.rate>=100&&f.rate<=200000&&
        cars_load_n(b,p+12,2)==f.align()&&cars_load32(b,p+8)==f.rate*f.align();
}
void ds_write_format(std::uint8_t* b,u32 p,const SoundFormat& f){
    cars_store_n(b,p,1,2);cars_store_n(b,p+2,f.channels,2);cars_store32(b,p+4,f.rate);
    cars_store32(b,p+8,f.rate*f.align());cars_store_n(b,p+12,f.align(),2);cars_store_n(b,p+14,f.bits,2);cars_store_n(b,p+16,0,2);
}
u32 ds_make(SoundObject o);
template<unsigned slot>void ds_missing(X86Context&,std::uint8_t*){throw std::runtime_error("DirectSound unimplemented COM slot "+std::to_string(slot));}
template<size_t... I>auto ds_defaults(std::index_sequence<I...>){return std::array<X86Handler,sizeof...(I)>{&ds_missing<I>...};}
void ds_query(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Audio);
    std::lock_guard guard(ds_state().mutex);auto& o=ds_obj(c,b);u32 id=arg(c,b,1),out=arg(c,b,2);
    if(!valid_buffer(out,4))return ret(c,b,ds_invalid,3);cars_store32(b,out,0);
    constexpr InputGuid factory={0x83,0xfa,0x9a,0x27,0x81,0x49,0xce,0x11,0xa5,0x21,0,0x20,0xaf,0x0b,0xe5,0x60};
    constexpr InputGuid factory8={0x93,0x7e,0x0a,0xc5,0x95,0xf3,0x34,0x48,0x9e,0xf6,0x7f,0xa9,0x9d,0xe5,9,0x66};
    constexpr InputGuid buffer={0x85,0xfa,0x9a,0x27,0x81,0x49,0xce,0x11,0xa5,0x21,0,0x20,0xaf,0x0b,0xe5,0x60};
    constexpr InputGuid buffer8={0x49,0xa4,0x25,0x68,0x24,0x75,0x82,0x4d,0x92,0x0f,0x50,0xe3,0x6a,0xb3,0xab,0x1e};
    constexpr InputGuid listener={0x84,0xfa,0x9a,0x27,0x81,0x49,0xce,0x11,0xa5,0x21,0,0x20,0xaf,0x0b,0xe5,0x60};
    constexpr InputGuid notify={0x83,0x07,0x21,0xb0,0xcd,0x89,0xd0,0x11,0xaf,0x08,0x00,0xa0,0xc9,0x25,0xcd,0x16};
    if(o.notify){
        if(di_guid(b,id,notify)){++o.refs;cars_store32(b,out,arg(c,b,0));return ret(c,b,0,3);}
        if(di_guid(b,id,di_iunknown)||di_guid(b,id,buffer)||di_guid(b,id,buffer8)){
            ++ds_state().objects.at(o.parent).refs;cars_store32(b,out,o.parent);return ret(c,b,0,3);
        }
        return ret(c,b,ds_nointerface,3);
    }
    if(o.buffer&&!o.primary&&(o.flags&ds_notify_cap)&&di_guid(b,id,notify)){
        if(!o.notify_handle){
            SoundObject alias;alias.notify=true;alias.parent=arg(c,b,0);
            auto g=ds_make(std::move(alias));if(!g)return ret(c,b,ds_oom,3);
            o.notify_handle=g;++o.refs;
        }else ++ds_state().objects.at(o.notify_handle).refs;
        cars_store32(b,out,o.notify_handle);return ret(c,b,0,3);
    }
    if(o.listener){
        if(di_guid(b,id,listener)){++o.refs;cars_store32(b,out,arg(c,b,0));return ret(c,b,0,3);}
        if(di_guid(b,id,di_iunknown)||di_guid(b,id,buffer)){++ds_state().objects.at(o.parent).refs;cars_store32(b,out,o.parent);return ret(c,b,0,3);}
        return ret(c,b,ds_nointerface,3);
    }
    if(o.primary&&(o.flags&0x10)&&di_guid(b,id,listener)){
        if(!o.listener_handle){
            SoundObject alias;alias.listener=true;alias.parent=arg(c,b,0);
            auto g=ds_make(std::move(alias));if(!g)return ret(c,b,ds_oom,3);
            o.listener_handle=g;++o.refs;
        }else ++ds_state().objects.at(o.listener_handle).refs;
        cars_store32(b,out,o.listener_handle);return ret(c,b,0,3);
    }
    if(!di_guid(b,id,di_iunknown)&&!(o.buffer?(di_guid(b,id,buffer)||(!o.primary&&di_guid(b,id,buffer8))):(di_guid(b,id,factory)||di_guid(b,id,factory8))))
        return ret(c,b,ds_nointerface,3);
    ++o.refs;cars_store32(b,out,arg(c,b,0));ret(c,b,0,3);
}
void ds_addref(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Audio);std::lock_guard guard(ds_state().mutex);ret(c,b,++ds_obj(c,b).refs,1);}
void ds_free_shadow(SoundObject& o){
    if(!o.shadow)return;
    auto it=rt().heap_blocks.find(o.shadow);
    if(it!=rt().heap_blocks.end())heap_erase_block(it);
    o.shadow=0;
}
void ds_release(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Audio);
    std::lock_guard guard(ds_state().mutex);u32 g=arg(c,b,0),n=--ds_obj(c,b).refs;
    if(!n){
        auto& object=ds_obj(c,b);const auto parent=object.parent;const bool notify=object.notify;ds_free_shadow(object);
        cars_store32(b,g,0);ds_state().objects.erase(g);
        if(parent){
            auto& p=ds_state().objects.at(parent);
            (notify?p.notify_handle:p.listener_handle)=0;
            if(!--p.refs){
                ds_free_shadow(p);cars_store32(b,parent,0);ds_state().objects.erase(parent);
                if(!notify)ds_state().master_gain=1;
            }
        }
    }ret(c,b,n,1);
}
void ds_create_buffer(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Audio);
    std::lock_guard guard(ds_state().mutex);auto desc=arg(c,b,1),out=arg(c,b,2);
    if(!valid_buffer(out,4))return ret(c,b,ds_invalid,4);cars_store32(b,out,0);
    if(arg(c,b,3))return ret(c,b,0x80040110u,4);
    if(!valid_buffer(desc,20)||(cars_load32(b,desc)!=20&&cars_load32(b,desc)!=36))return ret(c,b,ds_invalid,4);
    SoundObject o;o.buffer=true;o.flags=cars_load32(b,desc+4);o.primary=(o.flags&1)!=0;
    u32 bytes=cars_load32(b,desc+8),format=cars_load32(b,desc+16);
    std::cerr<<"[DSOUND] CreateSoundBuffer request flags=0x"<<std::hex<<o.flags<<std::dec<<" bytes="<<bytes<<" format=0x"<<std::hex<<format<<std::dec<<"\n";
    if((o.flags&(4|0x200))||(!o.primary&&(o.flags&0x10)))return ret(c,b,ds_unsupported,4); // hardware/secondary 3D/FX remain unsupported
    if(o.primary){if(bytes||format)return ret(c,b,ds_invalid,4);}
    else{
        if(!ds_format(b,format,o.fmt))return ret(c,b,ds_badformat,4);
        if(!bytes||bytes>4*1024*1024||bytes%o.fmt.align())return ret(c,b,ds_invalid,4);
        size_t used=0;for(auto& [id,v]:ds_state().objects){(void)id;used+=v.pcm.size();}
        if(used+bytes>96*1024*1024){std::cerr<<"[DSOUND] PCM budget exhausted used="<<used<<" request="<<bytes<<"\n";return ret(c,b,ds_oom,4);}
        o.pcm.assign(bytes,o.fmt.bits==8?128:0);o.flags|=8;
    }
    o.frequency=o.fmt.rate;
    std::cerr<<"[DSOUND] CreateSoundBuffer flags="<<std::hex<<o.flags<<std::dec<<" bytes="<<bytes<<" rate="<<o.fmt.rate<<" channels="<<o.fmt.channels<<" bits="<<o.fmt.bits<<"\n";
    auto obj=ds_make(std::move(o));if(!obj)return ret(c,b,ds_oom,4);
    cars_store32(b,out,obj);ret(c,b,0,4);
}
void ds_caps(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Audio);
    u32 p=arg(c,b,1);
    if(!valid_buffer(p,96)||cars_load32(b,p)<96)return ret(c,b,ds_invalid,2);
    std::memset(b+p,0,96);cars_store32(b,p,96);cars_store32(b,p+4,0xf1f);
    cars_store32(b,p+8,100);cars_store32(b,p+12,200000);cars_store32(b,p+16,1);ret(c,b,0,2);
}
void ds_duplicate(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Audio);
    std::lock_guard guard(ds_state().mutex);u32 out=arg(c,b,2);
    if(!valid_buffer(out,4))return ret(c,b,ds_invalid,3);cars_store32(b,out,0);
    auto it=ds_state().objects.find(arg(c,b,1));
    if(it==ds_state().objects.end()||!it->second.buffer||it->second.primary)return ret(c,b,ds_invalid,3);
    size_t used=0;for(auto& [id,v]:ds_state().objects){(void)id;used+=v.pcm.size();}
    if(used+it->second.pcm.size()>96*1024*1024)return ret(c,b,ds_oom,3);
    SoundObject o=it->second;o.refs=1;o.playing=false;o.locked=false;o.frame=0;o.shadow=0;
    o.notify_handle=0;o.notifications.clear();
    o.locks_since_report=o.unlocks_since_report=o.bytes_written=o.identical_bytes=o.wraps=0;o.last_unlock={};o.last_report={};
    auto obj=ds_make(std::move(o));if(!obj)return ret(c,b,ds_oom,3);
    cars_store32(b,out,obj);ret(c,b,0,3);
}
void ds_cooperative(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Audio);
    std::lock_guard guard(ds_state().mutex);auto level=arg(c,b,2);
    if(!rt().hwnds.contains(arg(c,b,1))||level<1||level>4)return ret(c,b,ds_invalid,3);
    ds_obj(c,b).cooperative=level;ret(c,b,0,3);
}
void ds_compact(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Audio);ret(c,b,0,1);}
void ds_get_speaker(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Audio);u32 out=arg(c,b,1);if(!valid_buffer(out,4))return ret(c,b,ds_invalid,2);cars_store32(b,out,4);ret(c,b,0,2);}
void ds_set_speaker(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Audio);ret(c,b,(arg(c,b,1)&255)==4?0:ds_unsupported,2);}
void ds_already(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Audio);ret(c,b,0x88780082u,2);}
void ds_certify(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Audio);auto p=arg(c,b,1);if(!valid_buffer(p,4))return ret(c,b,ds_invalid,2);cars_store32(b,p,1);ret(c,b,0,2);}
void ds_buf_caps(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Audio);
    std::lock_guard guard(ds_state().mutex);auto& o=ds_obj(c,b);auto p=arg(c,b,1);
    if(!valid_buffer(p,20)||cars_load32(b,p)<20)return ret(c,b,ds_invalid,2);
    std::memset(b+p,0,20);cars_store32(b,p,20);cars_store32(b,p+4,o.flags);cars_store32(b,p+8,o.pcm.size());ret(c,b,0,2);
}
u32 ds_cursor(const SoundObject& o){return o.pcm.empty()?0:u32(size_t(o.frame)% (o.pcm.size()/o.fmt.align()))*o.fmt.align();}
u32 ds_write_cursor(const SoundObject& o){return o.pcm.empty()?0:(ds_cursor(o)+(o.frequency/50)*o.fmt.align())%o.pcm.size();}
void ds_position(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Audio);
    if(rt().checkpoint_thread)rt().checkpoint_thread(c);
    std::lock_guard guard(ds_state().mutex);auto& o=ds_obj(c,b);auto p=arg(c,b,1),w=arg(c,b,2);
    if((p&&!valid_buffer(p,4))||(w&&!valid_buffer(w,4)))return ret(c,b,ds_invalid,3);
    if(rt().trace&&o.playing&&!o.primary&&o.loop){
        const auto now=std::chrono::steady_clock::now();
        if(now-o.last_report>=std::chrono::seconds(1)){
            const auto age=o.last_unlock==std::chrono::steady_clock::time_point{}?-1:std::chrono::duration_cast<std::chrono::milliseconds>(now-o.last_unlock).count();
            std::cerr<<"[DSOUND-STREAM] buffer="<<arg(c,b,0)<<" play="<<ds_cursor(o)<<" write="<<ds_write_cursor(o)
                     <<" locks_since_report="<<o.locks_since_report<<" unlocks_since_report="<<o.unlocks_since_report
                     <<" last_unlock_age_ms="<<age<<" bytes_written="<<o.bytes_written<<" identical_bytes="<<o.identical_bytes
                     <<" wraps="<<o.wraps<<" missed_callbacks="<<ds_state().missed_callbacks.load(std::memory_order_relaxed)<<"\n";
            o.last_report=now;o.locks_since_report=o.unlocks_since_report=0;
        }
    }
    if(p)cars_store32(b,p,ds_cursor(o));if(w)cars_store32(b,w,ds_write_cursor(o));ret(c,b,0,3);
}
void ds_get_format(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Audio);
    std::lock_guard guard(ds_state().mutex);auto& o=ds_obj(c,b);auto p=arg(c,b,1),n=arg(c,b,2),out=arg(c,b,3);
    if((out&&!valid_buffer(out,4))||(p&&(n<18||!valid_buffer(p,18)))||(!p&&!out))return ret(c,b,ds_invalid,4);
    if(p)ds_write_format(b,p,o.fmt);if(out)cars_store32(b,out,18);ret(c,b,0,4);
}
template<unsigned which>void ds_get_value(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Audio);
    std::lock_guard guard(ds_state().mutex);auto& o=ds_obj(c,b);auto p=arg(c,b,1);
    if(!valid_buffer(p,4))return ret(c,b,ds_invalid,2);
    if constexpr(which==0)cars_store32(b,p,o.volume);
    if constexpr(which==1)cars_store32(b,p,o.pan);
    if constexpr(which==2)cars_store32(b,p,o.frequency);
    if constexpr(which==3)cars_store32(b,p,(o.playing?1:0)|(o.playing&&o.loop?4:0)|(ds_state().failed.load()?2:0));
    ret(c,b,0,2);
}
void ds_buf_already(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Audio);ret(c,b,0x88780082u,3);}
void ds_lock(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Audio);
    std::lock_guard guard(ds_state().mutex);auto& o=ds_obj(c,b);u32 off=arg(c,b,1),n=arg(c,b,2),p1=arg(c,b,3),n1=arg(c,b,4),p2=arg(c,b,5),n2=arg(c,b,6),flags=arg(c,b,7);
    if(o.primary||o.locked||o.pcm.empty())return ret(c,b,ds_badcall,8);
    if(!valid_buffer(p1,4)||!valid_buffer(n1,4)||(p2&&!valid_buffer(p2,4))||(n2&&!valid_buffer(n2,4)))return ret(c,b,ds_invalid,8);
    if(flags&1)off=ds_write_cursor(o);if(flags&2){off=0;n=o.pcm.size();}
    if(off>=o.pcm.size()||!n||n>o.pcm.size()||(flags&~3u))return ret(c,b,ds_invalid,8);
    u32 first=std::min(n,u32(o.pcm.size()-off)),second=n-first;
    if(second&&(!p2||!n2))return ret(c,b,ds_invalid,8);
    // PCM lock memory is transient, not an immortal allocation in the
    // 16 MiB COM/graphics arena. Use the coalescing Win32 heap instead.
    if(!o.shadow){
        const u32 size=static_cast<u32>(o.pcm.size()),capacity=heap_capacity(size);
        auto p=heap_has_room(Runtime::process_heap,capacity)?find_heap_gap(capacity):0;
        if(p){heap_insert_block(p,Runtime::HeapBlock{Runtime::process_heap,capacity,size});o.shadow=p;}
    }
    if(!o.shadow){
        std::cerr<<"[DSOUND] Lock allocation failed bytes="<<o.pcm.size()<<" COM cursor=0x"<<std::hex<<rt().heap<<std::dec<<"\n";
        return ret(c,b,ds_oom,8);
    }
    std::memcpy(b+o.shadow+off,o.pcm.data()+off,first);
    if(second)std::memcpy(b+o.shadow,o.pcm.data(),second);
    cars_store32(b,p1,o.shadow+off);cars_store32(b,n1,first);
    if(p2)cars_store32(b,p2,second?o.shadow:0);if(n2)cars_store32(b,n2,second);
    o.locked=true;o.lock_offset=off;o.lock_first=first;o.lock_second=second;++o.locks_since_report;ret(c,b,0,8);
}
void ds_unlock(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Audio);
    std::lock_guard guard(ds_state().mutex);auto& o=ds_obj(c,b);u32 p=arg(c,b,1),n=arg(c,b,2),p2=arg(c,b,3),n2=arg(c,b,4);
    if(!o.locked||p!=o.shadow+o.lock_offset||n>o.lock_first||n2>o.lock_second||(n2&&p2!=o.shadow))return ret(c,b,ds_invalid,5);
    if(rt().trace){
        for(u32 i=0;i<n;++i)o.identical_bytes+=o.pcm[o.lock_offset+i]==b[p+i];
        for(u32 i=0;i<n2;++i)o.identical_bytes+=o.pcm[i]==b[p2+i];
    }
    o.bytes_written+=std::uint64_t(n)+n2;++o.unlocks_since_report;o.last_unlock=std::chrono::steady_clock::now();
    std::memcpy(o.pcm.data()+o.lock_offset,b+p,n);if(n2)std::memcpy(o.pcm.data(),b+p2,n2);
    o.locked=false;ds_free_shadow(o);ret(c,b,0,5);
}
void ds_play(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Audio);
    std::lock_guard guard(ds_state().mutex);auto& o=ds_obj(c,b);u32 flags=arg(c,b,3);
    if(ds_state().failed.load())return ret(c,b,ds_lost,4);
    if(flags&~1u)return ret(c,b,ds_unsupported,4);
    o.playing=true;o.loop=flags&1;ret(c,b,0,4);
}
void ds_set_position(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Audio);
    std::lock_guard guard(ds_state().mutex);auto& o=ds_obj(c,b);u32 p=arg(c,b,1);
    if(o.primary||p>=o.pcm.size())return ret(c,b,ds_invalid,2);
    o.frame=p/o.fmt.align();ret(c,b,0,2);
}
void ds_set_format(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Audio);
    std::lock_guard guard(ds_state().mutex);auto& o=ds_obj(c,b);SoundFormat f;
    if(!o.primary)return ret(c,b,ds_badcall,2);
    if(!ds_format(b,arg(c,b,1),f))return ret(c,b,ds_badformat,2);
    o.fmt=f;o.frequency=f.rate;ret(c,b,0,2);
}
template<unsigned which>void ds_set_value(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Audio);
    std::lock_guard guard(ds_state().mutex);auto& o=ds_obj(c,b);int v=static_cast<int>(arg(c,b,1));
    if(!(o.flags&(which==0?0x80:which==1?0x40:0x20)))return ret(c,b,ds_control,2);
    if constexpr(which==0){if(v<-10000||v>0)return ret(c,b,ds_invalid,2);o.volume=v;}
    if constexpr(which==1){if(v<-10000||v>10000)return ret(c,b,ds_invalid,2);o.pan=v;}
    if constexpr(which==2){if(v==0)v=o.fmt.rate;if(v<100||v>200000)return ret(c,b,ds_invalid,2);o.frequency=v;}
    o.gains();if(o.primary&&which==0)ds_state().master_gain=std::pow(10.f,o.volume/2000.f);ret(c,b,0,2);
}
void ds_stop(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Audio);
    std::lock_guard guard(ds_state().mutex);auto& o=ds_obj(c,b);
    if(o.playing){o.playing=false;o.signal_stop();}
    ret(c,b,0,1);
}
void ds_set_notifications(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Audio);
    std::lock_guard guard(ds_state().mutex);
    auto& o=ds_state().objects.at(ds_obj(c,b).parent);
    const auto count=arg(c,b,1),positions=arg(c,b,2);
    if(o.playing)return ret(c,b,ds_badcall,3);
    if(count>256||(count&&!valid_buffer(positions,count*8)))return ret(c,b,ds_invalid,3);
    std::vector<SoundNotification> pending;pending.reserve(count);
    std::lock_guard events(rt().sync_mutex);
    for(u32 i=0;i<count;++i){
        const auto offset=cars_load32(b,positions+i*8);
        if((offset==ds_notify_stop?i+1!=count:offset>=o.pcm.size())||
           (!pending.empty()&&offset<pending.back().offset))return ret(c,b,ds_invalid,3);
        const auto event=rt().sync_handles.find(cars_load32(b,positions+i*8+4));
        if(event==rt().sync_handles.end()||!event->second->event||event->second->thread)
            return ret(c,b,ds_invalid,3);
        pending.push_back({offset,event->second});
    }
    o.notifications=std::move(pending);
    if(rt().trace)std::cerr<<"[DSOUND] position notifications="<<count<<'\n';
    ret(c,b,0,3);
}
void ds_restore(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Audio);ret(c,b,ds_state().failed.load()?ds_lost:0,1);}
// Listener COM settings are validated and retained, including deferred updates.
// Spatialized secondary buffers remain explicitly unsupported; no fake 3D playback.
template<unsigned off,unsigned count>void ds_listener_get(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Audio);
    std::lock_guard guard(ds_state().mutex);auto p=arg(c,b,1);
    if(!valid_buffer(p,count*4))return ret(c,b,ds_invalid,2);
    std::memcpy(b+p,ds_state().listener_params.data()+off,count*4);ret(c,b,0,2);
}
void ds_listener_all(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Audio);
    std::lock_guard guard(ds_state().mutex);auto p=arg(c,b,1);
    if(!valid_buffer(p,64)||cars_load32(b,p)!=64)return ret(c,b,ds_invalid,2);
    std::memcpy(b+p+4,ds_state().listener_params.data(),60);ret(c,b,0,2);
}
void ds_listener_orientation(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Audio);
    std::lock_guard guard(ds_state().mutex);auto f=arg(c,b,1),t=arg(c,b,2);
    if(!valid_buffer(f,12)||!valid_buffer(t,12))return ret(c,b,ds_invalid,3);
    std::memcpy(b+f,ds_state().listener_params.data()+6,12);std::memcpy(b+t,ds_state().listener_params.data()+9,12);ret(c,b,0,3);
}
bool ds_listener_valid(const std::array<float,15>& p){
    for(auto f:p)if(!std::isfinite(f))return false;
    return p[12]>0&&p[13]>=0&&p[13]<=10&&p[14]>=0&&p[14]<=10;
}
template<unsigned off,unsigned count>void ds_listener_set(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Audio);
    std::lock_guard guard(ds_state().mutex);auto apply=arg(c,b,count+1);
    if(apply>1)return ret(c,b,ds_invalid,count+2);
    auto p=apply?ds_state().listener_pending:ds_state().listener_params;
    for(unsigned i=0;i<count;++i){u32 raw=arg(c,b,1+i);std::memcpy(&p[off+i],&raw,4);}
    if(!ds_listener_valid(p))return ret(c,b,ds_invalid,count+2);
    if(!apply)ds_state().listener_params=p;
    for(unsigned i=0;i<count;++i)ds_state().listener_pending[off+i]=p[off+i];
    ret(c,b,0,count+2);
}
void ds_listener_setall(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Audio);
    std::lock_guard guard(ds_state().mutex);auto addr=arg(c,b,1),apply=arg(c,b,2);
    if(!valid_buffer(addr,64)||cars_load32(b,addr)!=64||apply>1)return ret(c,b,ds_invalid,3);
    std::array<float,15> p;std::memcpy(p.data(),b+addr+4,60);
    if(!ds_listener_valid(p))return ret(c,b,ds_invalid,3);
    ds_state().listener_pending=p;if(!apply)ds_state().listener_params=p;ret(c,b,0,3);
}
void ds_listener_commit(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Audio);
    std::lock_guard guard(ds_state().mutex);ds_state().listener_params=ds_state().listener_pending;ret(c,b,0,1);
}
u32 ds_make(SoundObject o){
    auto& state=ds_state();
    if(state.objects.size()>=1024){std::cerr<<"[DSOUND] object limit reached\n";return 0;}
    auto& vt=o.notify?state.notify_vt:o.listener?state.listener_vt:o.buffer?state.buffer_vt:state.factory_vt;
    if(!vt){
        auto h=ds_defaults(std::make_index_sequence<24>{});h[0]=ds_query;h[1]=ds_addref;h[2]=ds_release;
        if(o.notify){h[3]=ds_set_notifications;}
        else if(o.listener){
            h[3]=ds_listener_all;h[4]=ds_listener_get<12,1>;h[5]=ds_listener_get<14,1>;h[6]=ds_listener_orientation;h[7]=ds_listener_get<0,3>;h[8]=ds_listener_get<13,1>;h[9]=ds_listener_get<3,3>;
            h[10]=ds_listener_setall;h[11]=ds_listener_set<12,1>;h[12]=ds_listener_set<14,1>;h[13]=ds_listener_set<6,6>;h[14]=ds_listener_set<0,3>;h[15]=ds_listener_set<13,1>;h[16]=ds_listener_set<3,3>;h[17]=ds_listener_commit;
        }else if(o.buffer){
            h[3]=ds_buf_caps;h[4]=ds_position;h[5]=ds_get_format;h[6]=ds_get_value<0>;h[7]=ds_get_value<1>;h[8]=ds_get_value<2>;h[9]=ds_get_value<3>;
            h[10]=ds_buf_already;h[11]=ds_lock;h[12]=ds_play;h[13]=ds_set_position;h[14]=ds_set_format;h[15]=ds_set_value<0>;h[16]=ds_set_value<1>;h[17]=ds_set_value<2>;h[18]=ds_stop;h[19]=ds_unlock;h[20]=ds_restore;
        }else{h[3]=ds_create_buffer;h[4]=ds_caps;h[5]=ds_duplicate;h[6]=ds_cooperative;h[7]=ds_compact;h[8]=ds_get_speaker;h[9]=ds_set_speaker;h[10]=ds_already;h[11]=ds_certify;}
        unsigned count=o.notify?4:o.listener?18:o.buffer?24:12;vt=di_alloc(count*4);if(!vt)return 0;
        for(unsigned i=0;i<count;++i){auto t=alloc_thunk(rt(),h[i]);cars_store32(rt().base,vt+4*i,t);if(rt().trace)rt().api_labels[t]=std::string(o.notify?"IDirectSoundNotify":o.listener?"IDirectSound3DListener":o.buffer?"IDirectSoundBuffer8":"IDirectSound8")+" slot "+std::to_string(i);}
    }
    auto g=di_alloc(4);if(!g)return 0;cars_store32(rt().base,g,vt);state.objects.emplace(g,std::move(o));return g;
}
void DirectSoundCreate8(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Audio);
    u32 guid=arg(c,b,0),out=arg(c,b,1);
    if(!valid_buffer(out,4))return ret(c,b,ds_invalid,3);
    cars_store32(b,out,0);if(arg(c,b,2))return ret(c,b,0x80040110u,3);
    constexpr InputGuid default_playback={0,0,0xf0,0xde,0x6d,0x9c,0xed,0x47,0xaa,0xf1,0x4d,0xda,0x8f,0x2b,0x5c,3};
    if(guid&&!di_guid(b,guid,default_playback))return ret(c,b,ds_nodriver,3);
    if(!rt().sound_state){
        auto state=std::make_shared<SoundState>();
        if(!state->open())return ret(c,b,ds_nodriver,3);
        rt().sound_state=std::move(state);
    }
    auto& state=ds_state();
    if(state.failed.load())return ret(c,b,ds_nodriver,3);
    std::lock_guard guard(state.mutex);
    auto g=ds_make(SoundObject{});if(!g)return ret(c,b,ds_oom,3);
    cars_store32(b,out,g);std::cerr<<"[DSOUND] DirectSoundCreate8 PCM mixer initialized\n";ret(c,b,0,3);
}
