package org.contatg.carsrecomp.carsprobe;

import android.content.Context;
import android.graphics.SurfaceTexture;
import android.opengl.*;
import android.os.*;
import android.view.Surface;
import java.io.*;
import java.util.concurrent.FutureTask;
import static android.opengl.EGL14.*;
import static android.opengl.GLES30.*;
import static android.opengl.GLES11Ext.GL_TEXTURE_EXTERNAL_OES;

// One consumer for the Vulkan producer. All EGL objects belong to this
// handler thread. Never read pixels back to Java or count swaps as game FPS.
final class DisplayPipeline implements AutoCloseable {
    private final HandlerThread thread=new HandlerThread("CarsDisplay");
    private Handler handler;
    private final Context context;
    private final PowerManager power;
    private final int w,h,ow,oh,refresh;
    private final boolean fsr,fg;
    private EGLDisplay display=EGL_NO_DISPLAY;
    private EGLContext gl=EGL_NO_CONTEXT;
    private EGLSurface window=EGL_NO_SURFACE;
    private SurfaceTexture stream;
    private Surface input;
    private int external,fb,capture,copy,easu,rcas,motion,mid;
    private int prev,current,flow,between,scaled,vs;
    private final float[] transform=new float[16];
    private long last,previousPeriod,lastStamp;
    private volatile boolean closed;
    private volatile int originals,generated;
    private int hot;
    private long nextThermal;
    private final Runnable failure;

    DisplayPipeline(Context c,int width,int height,int outWidth,int outHeight,
                    int hz,boolean scale,boolean interpolate,Runnable fail){
        context=c;power=c.getSystemService(PowerManager.class);
        w=width;h=height;ow=outWidth;oh=outHeight;refresh=hz;
        fsr=scale;fg=interpolate;failure=fail;
    }
    private String asset(String name)throws IOException{
        try(InputStream in=context.getAssets().open("display/"+name);
            ByteArrayOutputStream out=new ByteArrayOutputStream()){
            byte[] buf=new byte[8192];int n;
            while((n=in.read(buf))!=-1)out.write(buf,0,n);
            return out.toString("UTF-8");
        }
    }
    private static void check(boolean ok,String what){
        if(!ok)throw new IllegalStateException(what);
    }
    private int shader(int type,String name)throws IOException{
        int id=glCreateShader(type);glShaderSource(id,asset(name));glCompileShader(id);
        int[] ok=new int[1];glGetShaderiv(id,GL_COMPILE_STATUS,ok,0);
        if(ok[0]==0)throw new IOException(name+" "+glGetShaderInfoLog(id));
        return id;
    }
    private int program(String name)throws IOException{
        int p=glCreateProgram(),f=shader(GL_FRAGMENT_SHADER,name+".frag");
        glAttachShader(p,vs);glAttachShader(p,f);glLinkProgram(p);glDeleteShader(f);
        int[] ok=new int[1];glGetProgramiv(p,GL_LINK_STATUS,ok,0);
        if(ok[0]==0)throw new IOException(name+" "+glGetProgramInfoLog(p));
        glUseProgram(p);
        glUniform1i(glGetUniformLocation(p,"tex"),0);
        glUniform1i(glGetUniformLocation(p,"prior"),1);
        glUniform1i(glGetUniformLocation(p,"motion"),2);
        glUniform2f(glGetUniformLocation(p,"sizeOut"),ow,oh);
        return p;
    }
    private int texture(int width,int height){
        int[] t=new int[1];glGenTextures(1,t,0);
        int target=width==0?GL_TEXTURE_EXTERNAL_OES:GL_TEXTURE_2D;
        glBindTexture(target,t[0]);
        glTexParameteri(target,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        glTexParameteri(target,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(target,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        glTexParameteri(target,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        if(width!=0){
            glTexStorage2D(target,1,GL_RGBA8,width,height);
            target(t[0],width,height);
            check(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"Framebuffer");
        }
        return t[0];
    }
    private void target(int id,int width,int height){
        glBindFramebuffer(GL_FRAMEBUFFER,id==0?0:fb);
        if(id!=0)glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,id,0);
        glViewport(0,0,width,height);
    }
    Surface start(Surface screen)throws Exception{
        thread.start();handler=new Handler(thread.getLooper());
        FutureTask<Surface> setup=new FutureTask<>(()->{
            display=eglGetDisplay(EGL_DEFAULT_DISPLAY);
            check(eglInitialize(display,new int[1],0,new int[1],0),"EGL");
            EGLConfig[] cfg=new EGLConfig[1];int[] n=new int[1];
            int[] attrs={EGL_SURFACE_TYPE,EGL_WINDOW_BIT,EGL_RENDERABLE_TYPE,0x40,
                EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,EGL_NONE};
            check(eglChooseConfig(display,attrs,0,cfg,0,1,n,0)&&n[0]>0,"EGL config");
            gl=eglCreateContext(display,cfg[0],EGL_NO_CONTEXT,new int[]{EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE},0);
            check(gl!=EGL_NO_CONTEXT,"GLES 3");
            window=eglCreateWindowSurface(display,cfg[0],screen,new int[]{EGL_NONE},0);
            check(window!=EGL_NO_SURFACE&&eglMakeCurrent(display,window,window,gl),"EGL window");
            eglSwapInterval(display,1);
            vs=shader(GL_VERTEX_SHADER,"fullscreen.vert");
            capture=program("capture");copy=program("copy");
            if(fsr){easu=program("easu");rcas=program("rcas");}
            if(fg){motion=program("motion");mid=program("mid");}
            int[] id=new int[1];glGenFramebuffers(1,id,0);fb=id[0];
            current=texture(w,h);
            if(fg){prev=texture(w,h);flow=texture(w/12,h/12);between=texture(w,h);}
            if(fsr)scaled=texture(ow,oh);
            external=texture(0,0);
            check(glGetError()==GL_NO_ERROR,"GLES resources");
            stream=new SurfaceTexture(external);stream.setDefaultBufferSize(w,h);
            stream.setOnFrameAvailableListener(st->{
                if(closed)return;
                try{render();}
                catch(RuntimeException e){
                    android.util.Log.e("CarsDisplay","Falha de apresentação",e);
                    st.setOnFrameAvailableListener(null);
                    failure.run();
                    close();
                }
            },handler);
            input=new Surface(stream);
            return input;
        });
        handler.post(setup);
        return setup.get();
    }
    private void draw(int p,int tex,int dst,int x,int y){
        target(dst,x,y);
        glUseProgram(p);
        glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,tex);
        glDrawArrays(GL_TRIANGLES,0,3);
    }
    private void show(int tex){
        if(fsr){
            draw(easu,tex,scaled,ow,oh);
            draw(rcas,scaled,0,ow,oh);
        }else draw(copy,tex,0,ow,oh);
        check(glGetError()==GL_NO_ERROR&&eglSwapBuffers(display,window),"Swap");
    }
    private void render(){
        glActiveTexture(GL_TEXTURE0);
        stream.updateTexImage();
        // BufferQueue may coalesce updates while the GPU is busy.
        long stamp=stream.getTimestamp();
        if(stamp>0&&stamp==lastStamp)return;
        lastStamp=stamp;
        stream.getTransformMatrix(transform);
        long now=System.nanoTime(),period=now-last;
        if(now>=nextThermal){hot=power.getCurrentThermalStatus();nextThermal=now+500000000L;}
        target(current,w,h);
        glUseProgram(capture);glBindTexture(GL_TEXTURE_EXTERNAL_OES,external);
        glUniformMatrix4fv(glGetUniformLocation(capture,"transform"),1,false,transform,0);
        glDrawArrays(GL_TRIANGLES,0,3);
        if(fg&&hot==0&&FrameGate.allow(period,previousPeriod,refresh)){
            glActiveTexture(GL_TEXTURE1);glBindTexture(GL_TEXTURE_2D,prev);
            draw(motion,current,flow,w/12,h/12);
            glActiveTexture(GL_TEXTURE2);glBindTexture(GL_TEXTURE_2D,flow);
            draw(mid,current,between,w,h);
            show(between);generated++;
            // A second swap from the same producer must not replace the
            // midpoint in the same display cycle.
            long wait=now+period/2-System.nanoTime();
            if(wait>0)java.util.concurrent.locks.LockSupport.parkNanos(wait);
        }
        show(current);originals++;
        if(fg){int old=prev;prev=current;current=old;}
        previousPeriod=period;last=now;
    }
    String stats(){return "fsr1="+fsr+" fg="+fg+" originals="+originals+" interpolated="+generated;}
    @Override public synchronized void close(){
        if(closed)return;
        closed=true;
        if(handler==null)return;
        handler.post(()->{
            if(input!=null)input.release();
            if(stream!=null){stream.setOnFrameAvailableListener(null);stream.release();}
            if(display!=EGL_NO_DISPLAY){
                eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
                if(window!=EGL_NO_SURFACE)eglDestroySurface(display,window);
                if(gl!=EGL_NO_CONTEXT)eglDestroyContext(display,gl);
                eglTerminate(display);
            }
            eglReleaseThread();
            thread.quitSafely();
        });
    }
}
