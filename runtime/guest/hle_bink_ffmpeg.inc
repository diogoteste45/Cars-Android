// Native Bink 1 bridge; includes are supplied by hle_win32.cpp.
// Host-only FFmpeg state is indexed by a 32-bit guest metadata allocation.
struct NativeBink {
    AVFormatContext* format=nullptr;
    AVCodecContext *video=nullptr,*audio=nullptr;
    AVFrame *frame=av_frame_alloc(),*audio_frame=av_frame_alloc();
    AVPacket* packet=av_packet_alloc();
    SwsContext* scaler=nullptr;
    SwrContext* resampler=nullptr;
    int vi=-1,ai=-1;
    u32 width=0,height=0,frames=0,number=1,last=0,rate=0,div=0;
    bool decoded=false,sound=false,drained=false;
    float volume=1.0f;
    std::chrono::steady_clock::time_point epoch=std::chrono::steady_clock::now();
#if defined(__ANDROID__) && defined(CARS_ANDROID_AUDIO)
    AAudioStream* stream=nullptr;
    std::vector<float> pending;
    std::size_t consumed=0;
#endif
    // One frame of lookahead. Only the worker accesses video, demux and
    // conversion state until join_frame. Guest memory and audio stay on
    // the calling thread. The shared condition variable guards ownership.
    std::thread worker;
    std::mutex gate;
    std::condition_variable changed;
    bool submitted=false,busy=false,closing=false,converted=false,disable_worker=false;
    std::exception_ptr failure;
    std::vector<uint8_t> pixels;
    struct DropPacket {void operator()(AVPacket* p)const{av_packet_free(&p);}};
    std::vector<std::unique_ptr<AVPacket,DropPacket>> queued_audio;
    u32 scheduled=0,ready_on_time=0;
    ParallelRanges stripes;
    std::array<SwsContext*,16> contexts{};
    unsigned budget=1;
    std::atomic<bool> conversion_error{false};
    // Only split unscaled planar 4:2:0. Each task owns complete chroma
    // rows and a separate conversion context. No worker sees guest memory.
    static void band(void* ptr,unsigned first,unsigned end) noexcept {
        auto& m=*static_cast<NativeBink*>(ptr);
        const auto rows=2*(end-first),stride=(m.width*4+63u)&~63u;
        auto& ctx=m.contexts[first*16/(m.height/2)];
        ctx=sws_getCachedContext(ctx,m.width,rows,AV_PIX_FMT_YUV420P,
            m.width,rows,AV_PIX_FMT_BGRA,SWS_FAST_BILINEAR,nullptr,nullptr,nullptr);
        auto* f=m.frame;
        const uint8_t* src[]={f->data[0]+2*first*f->linesize[0],
            f->data[1]+first*f->linesize[1],f->data[2]+first*f->linesize[2],nullptr};
        uint8_t* dst[]={m.pixels.data()+std::size_t(2*first)*stride,nullptr,nullptr,nullptr};
        int lines[]={int(stride),0,0,0};
        if(!ctx||sws_scale(ctx,src,f->linesize,0,rows,dst,lines)!=int(rows))
            m.conversion_error.store(true);
    }
    void convert(){
        if(converted)return;
        if(budget>1&&height>=384&&!(height%2)&&!(width%16)&&
           frame->format==AV_PIX_FMT_YUV420P&&frame->width==int(width)&&frame->height==int(height)&&
           frame->linesize[0]>0&&frame->linesize[1]>0&&frame->linesize[2]>0){
            pixels.resize(std::size_t(width*4)*height+64);
            conversion_error=false;
            stripes.run(this,band,height/2,budget);
            if(!conversion_error){converted=true;return;}
        }
        scaler=sws_getCachedContext(scaler,frame->width,frame->height,
            static_cast<AVPixelFormat>(frame->format),width,height,AV_PIX_FMT_BGRA,
            SWS_FAST_BILINEAR,nullptr,nullptr,nullptr);
        if(!scaler)throw std::runtime_error("Bink color conversion initialization failed");
        const auto stride=(width*4+63u)&~63u;
        pixels.resize(std::size_t(stride)*height+64);
        uint8_t* out[]={pixels.data(),nullptr,nullptr,nullptr};
        int lines[]={int(stride),0,0,0};
        if(sws_scale(scaler,frame->data,frame->linesize,0,frame->height,out,lines)!=int(height))
            throw std::runtime_error("Bink color conversion failed");
        converted=true;
    }
    void loop(){
        std::unique_lock lock(gate);
        for(;;){
            changed.wait(lock,[this]{return closing||busy;});
            if(closing)return;
            lock.unlock();
            std::exception_ptr err;
            try{
                if(!decode(true,true))throw std::runtime_error("Bink lookahead decode failed");
                convert();
            }catch(...){err=std::current_exception();}
            lock.lock();
            failure=err;busy=false;changed.notify_all();
        }
    }
    void queue_frame(){
        if(disable_worker)return;
        if(!worker.joinable()){
            try{worker=std::thread([this]{loop();});}
            catch(const std::system_error&){disable_worker=true;return;}
        }
        std::lock_guard lock(gate);
        budget=rt().window?rt().window->vertex_budget():1u;
        ++scheduled;submitted=true;busy=true;changed.notify_one();
    }
    void join_frame(bool discard=false){
        std::unique_lock lock(gate);
        if(submitted&&!busy&&!discard)++ready_on_time;
        submitted=false;
        changed.wait(lock,[this]{return !busy;});
        if(discard){queued_audio.clear();failure=nullptr;return;}
        if(failure)std::rethrow_exception(failure);
        lock.unlock();
        for(auto& pkt:queued_audio)audio_packet(pkt.get());
        queued_audio.clear();
    }
    ~NativeBink(){
        if(worker.joinable()){
            {std::lock_guard lock(gate);closing=true;}
            changed.notify_one();worker.join();
        }
        std::fprintf(stderr,"[BINK] queued=%u frame_ready_at_join=%u rate=%u/%u\n",
            scheduled,ready_on_time,rate,div);
#if defined(__ANDROID__) && defined(CARS_ANDROID_AUDIO)
        if(stream){AAudioStream_requestStop(stream);AAudioStream_close(stream);}
#endif
        for(auto* ctx:contexts)sws_freeContext(ctx);
        std::fprintf(stderr,"[VIDEO-CPU] lanes=%u cpu_mask=%x parallel_pairs=%llu\n",
            stripes.max_lanes,stripes.cores.load(),(unsigned long long)stripes.parallel_items);
        swr_free(&resampler);sws_freeContext(scaler);av_packet_free(&packet);
        av_frame_free(&frame);av_frame_free(&audio_frame);
        avcodec_free_context(&video);avcodec_free_context(&audio);avformat_close_input(&format);
    }
    bool open_codec(int index,AVCodecContext*& ctx){
        auto* par=format->streams[index]->codecpar;
        const auto* codec=avcodec_find_decoder(par->codec_id);
        if(!codec)return false;
        ctx=avcodec_alloc_context3(codec);
        if(!ctx)return false;
        ctx->thread_count=1;
        return avcodec_parameters_to_context(ctx,par)>=0&&avcodec_open2(ctx,codec,nullptr)>=0;
    }
    bool open(const std::filesystem::path& path,bool enable_sound){
        if(!frame||!audio_frame||!packet)return false;
        // The original Bink 1 header provides exact frame count and rational FPS.
        std::ifstream in(path,std::ios::binary);std::array<unsigned char,44> hdr{};
        if(!in.read(reinterpret_cast<char*>(hdr.data()),hdr.size())||hdr[0]!='B'||hdr[1]!='I'||hdr[2]!='K')return false;
        auto le=[&](unsigned i){return u32(hdr[i])|(u32(hdr[i+1])<<8)|(u32(hdr[i+2])<<16)|(u32(hdr[i+3])<<24);};
        frames=le(8);width=le(20);height=le(24);rate=le(28);div=le(32);
        if(!frames||!width||!height||width>4096||height>4096||!rate||!div||double(rate)/div>240)return false;
        const auto* demux=av_find_input_format("bink");
        if(!demux||avformat_open_input(&format,path.c_str(),demux,nullptr)<0)return false;
        for(unsigned i=0;i<format->nb_streams;++i){
            auto* par=format->streams[i]->codecpar;
            if(vi<0&&par->codec_id==AV_CODEC_ID_BINKVIDEO)vi=int(i);
            if(ai<0&&(par->codec_id==AV_CODEC_ID_BINKAUDIO_RDFT||par->codec_id==AV_CODEC_ID_BINKAUDIO_DCT))ai=int(i);
        }
        if(vi<0||!open_codec(vi,video))return false;
        if(video->width!=int(width)||video->height!=int(height))return false;
        sound=enable_sound&&ai>=0;
        if(sound&&!open_codec(ai,audio)){std::cerr<<"[BINK] Audio decoder failed\n";return false;}
        epoch=std::chrono::steady_clock::now();
        return true;
    }
#if defined(__ANDROID__) && defined(CARS_ANDROID_AUDIO)
    bool start_audio(){
        if(stream)return true;
        AAudioStreamBuilder* builder=nullptr;
        if(AAudio_createStreamBuilder(&builder)!=AAUDIO_OK)return false;
        AAudioStreamBuilder_setDirection(builder,AAUDIO_DIRECTION_OUTPUT);
        AAudioStreamBuilder_setFormat(builder,AAUDIO_FORMAT_PCM_FLOAT);
        AAudioStreamBuilder_setChannelCount(builder,2);
        AAudioStreamBuilder_setSampleRate(builder,48000);
        AAudioStreamBuilder_setSharingMode(builder,AAUDIO_SHARING_MODE_SHARED);
        const auto result=AAudioStreamBuilder_openStream(builder,&stream);
        AAudioStreamBuilder_delete(builder);
        if(result!=AAUDIO_OK||!stream)return false;
        if(AAudioStream_getFormat(stream)!=AAUDIO_FORMAT_PCM_FLOAT||AAudioStream_getChannelCount(stream)!=2||
           AAudioStream_getSampleRate(stream)!=48000||AAudioStream_requestStart(stream)!=AAUDIO_OK){
            AAudioStream_close(stream);stream=nullptr;return false;
        }
        return true;
    }
    void pump_audio(){
        if(!stream||consumed>=pending.size())return;
        const auto count=AAudioStream_write(stream,pending.data()+consumed,
            static_cast<int32_t>((pending.size()-consumed)/2),0);
        if(count<0)throw std::runtime_error("Bink AAudio write failed");
        consumed+=std::size_t(count)*2;
        if(consumed==pending.size()){pending.clear();consumed=0;}
        else if(consumed>=8192){pending.erase(pending.begin(),pending.begin()+consumed);consumed=0;}
    }
    void output_audio(){
        if(!start_audio())throw std::runtime_error("Bink AAudio stream unavailable");
        if(!resampler){
            AVChannelLayout stereo=AV_CHANNEL_LAYOUT_STEREO;
            if(swr_alloc_set_opts2(&resampler,&stereo,AV_SAMPLE_FMT_FLT,48000,
                 &audio_frame->ch_layout,static_cast<AVSampleFormat>(audio_frame->format),
                 audio_frame->sample_rate,0,nullptr)<0||swr_init(resampler)<0)
                throw std::runtime_error("Bink audio resampling failed");
        }
        const int cap=swr_get_out_samples(resampler,audio_frame->nb_samples);
        if(cap<=0||cap>480000)throw std::runtime_error("Bink invalid audio frame size");
        std::vector<float> samples(std::size_t(cap)*2);
        uint8_t* out[]={reinterpret_cast<uint8_t*>(samples.data())};
        std::vector<const uint8_t*> input;
        const int planes=av_sample_fmt_is_planar(static_cast<AVSampleFormat>(audio_frame->format))?audio_frame->ch_layout.nb_channels:1;
        if(planes<1||planes>32)throw std::runtime_error("Bink invalid audio channels");
        for(int i=0;i<planes;++i)input.push_back(audio_frame->extended_data[i]);
        const int n=swr_convert(resampler,out,cap,input.data(),audio_frame->nb_samples);
        if(n<0)throw std::runtime_error("Bink audio conversion failed");
        for(int i=0;i<n*2;++i)samples[i]*=volume;
        pump_audio();
        if(pending.size()-consumed+std::size_t(n)*2>48000*2*4)
            throw std::runtime_error("Bink audio queue exceeded four seconds");
        pending.insert(pending.end(),samples.begin(),samples.begin()+n*2);pump_audio();
    }
#else
    void pump_audio(){}
    void output_audio(){throw std::runtime_error("Bink audio output unsupported on host");}
#endif
    void audio_packet(AVPacket* input){
        if(avcodec_send_packet(audio,input)<0)throw std::runtime_error("Bink audio packet rejected");
        for(;;){
            const int n=avcodec_receive_frame(audio,audio_frame);
            if(n==AVERROR(EAGAIN)||n==AVERROR_EOF)break;
            if(n<0)throw std::runtime_error("Bink audio decode failed");
            output_audio();av_frame_unref(audio_frame);
        }
    }
    bool decode(bool play=true,bool defer_audio=false){
        if(decoded)return true;
        for(;;){
            int rc=avcodec_receive_frame(video,frame);
            if(rc==0){decoded=true;return true;}
            if(rc==AVERROR_EOF)return false;
            if(rc!=AVERROR(EAGAIN)||drained)return false;
            rc=av_read_frame(format,packet);
            if(rc<0){drained=true;if(avcodec_send_packet(video,nullptr)<0)return false;continue;}
            if(packet->stream_index==vi)rc=avcodec_send_packet(video,packet);
            else if(packet->stream_index==ai&&audio&&play){
                if(defer_audio){
                    if(queued_audio.size()>=64)throw std::runtime_error("Bink audio packet limit");
                    std::unique_ptr<AVPacket,DropPacket> pkt(av_packet_clone(packet));
                    if(!pkt)throw std::bad_alloc();
                    queued_audio.push_back(std::move(pkt));
                }else audio_packet(packet);
            }
            av_packet_unref(packet);
            if(rc<0)return false;
        }
    }
    void advance(){last=number;decoded=converted=false;av_frame_unref(frame);if(number<frames)++number;}
    bool seek(u32 target){
        if(!target||target>frames)return false;
        if(av_seek_frame(format,vi,0,AVSEEK_FLAG_BACKWARD)<0)return false;
        avcodec_flush_buffers(video);if(audio)avcodec_flush_buffers(audio);
        av_packet_unref(packet);av_frame_unref(frame);av_frame_unref(audio_frame);
        swr_free(&resampler);
#if defined(__ANDROID__) && defined(CARS_ANDROID_AUDIO)
        if(stream){AAudioStream_requestStop(stream);AAudioStream_close(stream);stream=nullptr;}
        pending.clear();consumed=0;
#endif
        number=1;last=0;decoded=converted=false;drained=false;
        while(number<target){if(!decode(false))return false;advance();}
        epoch=std::chrono::steady_clock::now()-std::chrono::duration_cast<std::chrono::steady_clock::duration>(
            std::chrono::duration<double>(double(target-1)*div/rate));
        return true;
    }
};
NativeBink& bink_movie(u32 handle){
    auto it=rt().bink_movies.find(handle);
    if(it==rt().bink_movies.end())throw std::runtime_error("Bink invalid guest handle");
    return *static_cast<NativeBink*>(it->second.get());
}
void bink_metadata(std::uint8_t* b,u32 handle,const NativeBink& m){
    const u32 fields[]={m.width,m.height,m.frames,m.number,m.last,m.rate,m.div};
    for(unsigned i=0;i<7;++i)cars_store32(b,handle+i*4,fields[i]);
}
void BinkSetSoundSystemNative(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Video);
    // Cars selects the DirectSound callback. The native bridge owns audio,
    // never forwards a guest pointer to host FFmpeg or AAudio.
#if defined(__ANDROID__) && defined(CARS_ANDROID_AUDIO)
    rt().bink_sound_enabled=arg(c,b,0)!=0;
#else
    rt().bink_sound_enabled=false;
#endif
    ret(c,b,rt().bink_sound_enabled?1:0,2);
}
void BinkOpenDirectSoundNative(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Video);
    // Only the SetSoundSystem adapter is implemented; direct invocation is unsupported.
    throw std::runtime_error("BinkOpenDirectSound: direct callback invocation unsupported");
}
void BinkOpenNative(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Video);
    const auto address=arg(c,b,0),flags=arg(c,b,1);
    std::string name;
    if(flags||!address||!registry_string(b,address,name)||name.empty())return file_fail(c,b,87,2);
    const auto path=resolve_guest_path(file_name(b,address,false));
    if(path.empty())return file_fail(c,b,2,2);
    auto movie=std::make_shared<NativeBink>();
    if(!movie->open(path,rt().bink_sound_enabled)){
        std::cerr<<"[BINK] Unable to decode "<<path.filename().string()<<"\n";return file_fail(c,b,13,2);
    }
    constexpr u32 bytes=32;
    const auto p=heap_has_room(Runtime::process_heap,bytes)?find_heap_gap(bytes):0;
    if(!p)return file_fail(c,b,8,2);
    heap_insert_block(p,{Runtime::process_heap,bytes,bytes});
    std::memset(b+p,0,bytes);bink_metadata(b,p,*movie);
    rt().bink_movies.emplace(p,movie);
    std::cerr<<"[BINK] Native decoder opened "<<movie->width<<"x"<<movie->height<<" frames="<<movie->frames<<"\n";
    ret(c,b,p,2);
}
void BinkCloseNative(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Video);
    const auto p=arg(c,b,0);
    if(p){
        if(!rt().bink_movies.erase(p))throw std::runtime_error("BinkClose invalid handle");
        const auto it=rt().heap_blocks.find(p);
        if(it!=rt().heap_blocks.end())heap_erase_block(it);
    }
    ret(c,b,0,1);
}
void BinkDoFrameNative(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Video);
    const auto p=arg(c,b,0);auto& m=bink_movie(p);
    m.join_frame();
    if(!m.decode())throw std::runtime_error("Bink video decode failed");
    m.pump_audio();bink_metadata(b,p,m);ret(c,b,0,1);
}
void BinkNextFrameNative(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Video);
    const auto p=arg(c,b,0);auto& m=bink_movie(p);
    m.join_frame();
    if(!m.decoded)throw std::runtime_error("BinkNextFrame before BinkDoFrame");
    if(m.number==m.frames){if(!m.seek(1))throw std::runtime_error("Bink rewind failed");}
    else m.advance();
    bink_metadata(b,p,m);m.queue_frame();ret(c,b,0,1);
}
void BinkWaitNative(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Video);
    auto& m=bink_movie(arg(c,b,0));m.pump_audio();
    const auto elapsed=std::chrono::duration<double>(std::chrono::steady_clock::now()-m.epoch).count();
    const double remaining=double(m.number-1)*m.div/m.rate-elapsed;
    ret(c,b,remaining>0?1:0,1);
    // Preserve the Bink polling contract but yield whole milliseconds.
    if(remaining>=0.002&&rt().sleep_thread)
        rt().sleep_thread(c,static_cast<u32>(std::min(4.0,remaining*1000-1.0)));
}
void BinkGotoNative(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Video);
    const auto p=arg(c,b,0),target=arg(c,b,1);auto& m=bink_movie(p);
    m.join_frame(true);
    if(!m.seek(target))throw std::runtime_error("Bink seek failed");
    bink_metadata(b,p,m);ret(c,b,0,3);
}
void BinkSetVolumeNative(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Video);
    auto& m=bink_movie(arg(c,b,0));
    if(arg(c,b,1)!=0)throw std::runtime_error("Bink only supports first audio track");
    m.volume=float(std::clamp(static_cast<std::int32_t>(arg(c,b,2)),0,32768))/32768.0f;
    ret(c,b,0,3);
}
void BinkCopyToBufferNative(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Video);
    auto& m=bink_movie(arg(c,b,0));const auto dest=arg(c,b,1),pitch=arg(c,b,2),height=arg(c,b,3),
        x=arg(c,b,4),y=arg(c,b,5),flags=arg(c,b,6);
    m.join_frame();
    // Cars requests BINKSURFACE32 (3), a little-endian BGRA pixel buffer.
    if(flags!=3||!m.decoded||pitch>0x7fffffffu||std::uint64_t(x)*4+std::uint64_t(m.width)*4>pitch||
        std::uint64_t(y)+m.height>height)throw std::runtime_error("Bink unsupported surface or geometry");
    const auto first=std::uint64_t(dest)+std::uint64_t(y)*pitch+std::uint64_t(x)*4;
    const auto span=std::uint64_t(m.height-1)*pitch+std::uint64_t(m.width)*4;
    if(first+span>0x100000000ull||!valid_buffer(static_cast<u32>(first),span))throw std::runtime_error("Bink guest destination out of bounds");
    m.convert();
    const auto stride=(m.width*4+63u)&~63u;
    if(pitch==stride&&pitch==m.width*4)
        std::memcpy(b+first,m.pixels.data(),std::size_t(pitch)*m.height);
    else for(u32 row=0;row<m.height;++row)
        std::memcpy(b+first+std::uint64_t(row)*pitch,m.pixels.data()+std::size_t(row)*stride,m.width*4);
    ret(c,b,0,7);
}
