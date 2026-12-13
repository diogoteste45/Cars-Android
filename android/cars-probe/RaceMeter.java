package org.contatg.carsrecomp.carsprobe;

import android.app.ActivityManager;
import android.content.Context;
import android.graphics.*;
import android.os.*;
import android.view.View;
import java.io.*;
import java.util.Locale;

/** All filesystem sampling is off the UI and render threads. */
final class RaceMeter extends View {
    private final Paint ink=new Paint(Paint.ANTI_ALIAS_FLAG);
    private final String[] labels;
    private final int[] colors={0xff75e6ab,0xff75e6ab,0xff8fc9ff,0xff8fc9ff,0xffffa89b};
    private volatile String[] values={"—","—","—","—","—"};
    private final ActivityManager am;
    private final HandlerThread worker=new HandlerThread("cars-meter",android.os.Process.THREAD_PRIORITY_BACKGROUND);
    private Handler samples;
    private long lastTime, lastCpu, lastFrames;
    private final long[] times=new long[10],counts=new long[10];
    private final int[] peaks=new int[10];
    private int cursor=0,slowTicks=0;
    private final ProbeActivity game;
    private final int cores;
    private static final String KGSL="/sys/class/kgsl/kgsl-3d0/";
    RaceMeter(ProbeActivity a,String gpu){
        super(a);
        game=a;
        am=a.getSystemService(ActivityManager.class);
        cores=Math.max(1,Runtime.getRuntime().availableProcessors());
        String cpu=Build.MODEL.equalsIgnoreCase("25062RN2DL")?"Snapdragon 685":
            Build.VERSION.SDK_INT>=31?Build.SOC_MODEL:"CPU";
        if(cpu.isEmpty()||cpu.equalsIgnoreCase("unknown"))cpu="CPU";
        labels=new String[]{shorten(gpu.replace("(TM)","").trim()),"MEM APP",shorten(cpu),"RAM","VULKAN"};
        ink.setTypeface(Typeface.MONOSPACE);
    }
    private static String shorten(String s){return s.length()>15?s.substring(0,14)+"…":s;}
    private static String read(String path){
        try(BufferedReader f=new BufferedReader(new FileReader(path),512)){
            String v=f.readLine();return v==null?"":v.trim();
        }catch(Exception ignored){return "";}
    }
    private static long number(String file){
        try{return Long.parseLong(read(file));}catch(Exception ignored){return 0;}
    }
    private String gpuLoad(){
        try{
            String[] n=read(KGSL+"gpubusy").split("\\s+");
            long busy=Long.parseLong(n[0]),total=Long.parseLong(n[1]);
            if(total>0&&busy>=0&&busy<=total)return Math.round(100.0*busy/total)+"%";
        }catch(Exception ignored){}
        return "—";
    }
    private String rss(){
        try(BufferedReader f=new BufferedReader(new FileReader("/proc/self/status"))){
            for(String line;(line=f.readLine())!=null;)if(line.startsWith("VmRSS:"))
                return Long.parseLong(line.split("\\s+")[1])/1024+" MB";
        }catch(Exception ignored){}
        return "—";
    }
    private String clock(long mhz){return mhz>0?mhz+" MHz":"—";}
    private final Runnable tick=new Runnable(){
        public void run(){
            long now=SystemClock.elapsedRealtime(),cpu=android.os.Process.getElapsedCpuTime();
            long frames=game.frameCount(),dt=Math.max(1,now-lastTime);
            int peak=game.takePeak();
            long frameDelta=Math.max(0,frames-lastFrames);
            times[cursor]=dt;counts[cursor]=frameDelta;peaks[cursor]=peak;
            cursor=(cursor+1)%times.length;
            slowTicks=frameDelta*1000<dt*2?Math.min(slowTicks+1,times.length):0;
            long window=dt,shown=frameDelta;
            for(int i=2;i<=slowTicks;i++){
                int j=(cursor+times.length-i)%times.length;
                window+=times[j];shown+=counts[j];peak=Math.max(peak,peaks[j]);
            }
            long freq=0;
            for(int i=0;i<cores;i++)freq=Math.max(freq,number("/sys/devices/system/cpu/cpu"+i+"/cpufreq/scaling_cur_freq"));
            ActivityManager.MemoryInfo info=new ActivityManager.MemoryInfo();
            am.getMemoryInfo(info);
            long load=Math.min(100,Math.round(100.0*(cpu-lastCpu)/dt/cores));
            values=new String[]{gpuLoad()+"   "+clock(number(KGSL+"gpuclk")/1000000),rss(),
                load+"%   "+clock(freq/1000),(info.totalMem-info.availMem)/1048576+" MB",
                String.format(Locale.US,slowTicks>1?"%.2f FPS (%.0fs) %s":"%.1f FPS (%.0fs) %s",1000.0*shown/window,window/1000.0,peak>0?"pico "+peak+" ms":"—")};
            lastCpu=cpu;lastTime=now;lastFrames=frames;
            postInvalidateOnAnimation();
            samples.postDelayed(this,1000);
        }
    };
    @Override protected void onAttachedToWindow(){
        super.onAttachedToWindow();
        lastTime=SystemClock.elapsedRealtime();lastCpu=android.os.Process.getElapsedCpuTime();lastFrames=game.frameCount();
        worker.start();samples=new Handler(worker.getLooper());samples.postDelayed(tick,1000);
    }
    @Override protected void onDetachedFromWindow(){
        samples.removeCallbacksAndMessages(null);worker.quitSafely();super.onDetachedFromWindow();
    }
    @Override protected void onDraw(Canvas canvas){
        float w=getWidth(),h=getHeight(),row=h/5.6f;
        ink.setColor(0xb0121925);canvas.drawRoundRect(0,0,w,h,row*.45f,row*.45f,ink);
        String[] snapshot=values;
        for(int i=0;i<5;i++){
            float y=row*(i+1.05f);
            ink.setTextSize(Math.min(row*.82f,w*.041f));
            ink.setColor(colors[i]);canvas.drawText(labels[i],w*.026f,y,ink);
            ink.setColor(i==4?Color.WHITE:0xffffae63);
            if(ink.measureText(snapshot[i])>w*.55f)ink.setTextSize(ink.getTextSize()*w*.55f/ink.measureText(snapshot[i]));
            canvas.drawText(snapshot[i],w*.43f,y,ink);
        }
    }
}
