package org.contatg.carsrecomp.carsprobe;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.view.Surface;
import android.view.View;
import android.view.MotionEvent;
import android.view.KeyEvent;
import android.view.InputDevice;
import android.hardware.input.InputManager;
import android.view.Gravity;
import android.graphics.*;
import android.os.Handler;
import android.os.SystemClock;
import android.view.SurfaceView;
import android.view.SurfaceHolder;
import android.widget.*;
import java.io.*;
import java.util.ArrayDeque;

public class ProbeActivity extends Activity {
    static { System.loadLibrary("cars_cars_probe"); }
    private native String runProbe(String path,String log,Surface surface,String libraries,String driver,String mode,String diagnostics,String backend,boolean collectMissing);
    private String prepareDriver(String mode) throws IOException {
        if("system".equals(mode))return "";
        if(!"gen8".equals(mode)&&!"r5".equals(mode)&&!"panvk".equals(mode))throw new IOException("Driver inválido");
        File directory=new File(getFilesDir(),"drivers/"+mode);
        if(!directory.isDirectory()&&!directory.mkdirs())throw new IOException("Pasta do driver");
        for(String name:"panvk".equals(mode)?new String[]{"libvulkan_panfrost.so"}:new String[]{"libvulkan_freedreno.so","meta.json"}){
            File target=new File(directory,name);
            String asset="drivers/"+mode+"/"+name;
            // Never replace an identical installed library: doing so unlinks
            // an inode that the Vulkan loader may still have mapped.
            byte[] expected;
            try(InputStream in=getAssets().open(asset)){expected=digest(in);}
            if(target.isFile()){
                try(InputStream in=new FileInputStream(target)){
                    if(java.security.MessageDigest.isEqual(expected,digest(in)))continue;
                }
                if(name.endsWith(".so")&&driverMapped(target))
                    throw new IOException("Driver anterior ainda carregado. Feche o Cars e abra novamente.");
            }
            File temp=File.createTempFile("driver-", ".tmp",directory);
            try{
                try(InputStream in=getAssets().open(asset);FileOutputStream out=new FileOutputStream(temp)){
                    byte[] buf=new byte[65536];int n;while((n=in.read(buf))!=-1)out.write(buf,0,n);
                    out.getFD().sync();
                }
                try(InputStream in=new FileInputStream(temp)){
                    if(!java.security.MessageDigest.isEqual(expected,digest(in)))throw new IOException("SHA-256 do driver inválido");
                }
                if(!temp.renameTo(target))throw new IOException("Instalação do driver");
            }finally{temp.delete();}
        }
        return directory.getAbsolutePath();
    }
    private static byte[] digest(InputStream in) throws IOException{
        try{
            java.security.MessageDigest md=java.security.MessageDigest.getInstance("SHA-256");
            byte[] buf=new byte[65536];int n;while((n=in.read(buf))!=-1)md.update(buf,0,n);
            return md.digest();
        }catch(java.security.NoSuchAlgorithmException e){throw new IOException(e);}
    }
    private static boolean driverMapped(File file) throws IOException{
        String absolute=file.getAbsolutePath(),canonical=file.getCanonicalPath();
        try(BufferedReader in=new BufferedReader(new FileReader("/proc/self/maps"))){
            String line;while((line=in.readLine())!=null)if(line.contains(absolute)||line.contains(canonical))return true;
        }
        return false;
    }
    private native boolean prepareRun(int cap, boolean eco);
    private native void markPhase(int phase);
    private native void setInput(int mask);
    private Pad pad;
    private int buttons, axes;
    private final android.util.SparseBooleanArray pressed = new android.util.SparseBooleanArray();
    private final InputManager.InputDeviceListener devices = new InputManager.InputDeviceListener() {
        public void onInputDeviceAdded(int id) {}
        public void onInputDeviceChanged(int id) {}
        public void onInputDeviceRemoved(int id) {
            pressed.clear(); buttons = axes = 0;
            publishInput();
        }
    };
    private void publishInput() {
        setInput(buttons | axes | (pad == null ? 0 : pad.mask));
    }
    private void clearInput() {
        pressed.clear(); buttons = axes = 0;
        if (pad != null) {
            pad.mask = 0;
            pad.invalidate();
        }
        setInput(0);
    }
    private static int buttonMask(int key) {
        switch (key) {
            case KeyEvent.KEYCODE_DPAD_UP: return 1;
            case KeyEvent.KEYCODE_BUTTON_R2: return 1024;
            case KeyEvent.KEYCODE_DPAD_DOWN: return 2;
            case KeyEvent.KEYCODE_BUTTON_L2: return 16;
            case KeyEvent.KEYCODE_DPAD_LEFT: return 4;
            case KeyEvent.KEYCODE_DPAD_RIGHT: return 8;
            case KeyEvent.KEYCODE_BUTTON_R1: return 2048;
            case KeyEvent.KEYCODE_BUTTON_X: return 32;
            case KeyEvent.KEYCODE_BUTTON_Y: return 64;
            case KeyEvent.KEYCODE_BUTTON_L1: return 4096;
            case KeyEvent.KEYCODE_BUTTON_A: case KeyEvent.KEYCODE_BUTTON_START: return 128;
            case KeyEvent.KEYCODE_BUTTON_B: return 256;
            case KeyEvent.KEYCODE_BUTTON_SELECT: return 512;
            default: return 0;
        }
    }
    @Override public boolean dispatchKeyEvent(KeyEvent event) {
        int bit = buttonMask(event.getKeyCode());
        if (!started || finished || bit == 0 || !event.isFromSource(InputDevice.SOURCE_GAMEPAD)
                || event.getAction() == KeyEvent.ACTION_MULTIPLE) return super.dispatchKeyEvent(event);
        // Aliases (e.g. A and Start) can be held independently.
        if (event.getAction() == KeyEvent.ACTION_DOWN) pressed.put(event.getKeyCode(), true);
        else pressed.delete(event.getKeyCode());
        buttons = 0;
        for (int i = 0; i < pressed.size(); ++i) buttons |= buttonMask(pressed.keyAt(i));
        publishInput();
        return true;
    }
    @Override public boolean onGenericMotionEvent(MotionEvent event) {
        if (!started || finished || !event.isFromSource(InputDevice.SOURCE_JOYSTICK))
            return super.onGenericMotionEvent(event);
        float x = event.getAxisValue(MotionEvent.AXIS_X);
        float hatX = event.getAxisValue(MotionEvent.AXIS_HAT_X);
        float hatY = event.getAxisValue(MotionEvent.AXIS_HAT_Y);
        float rt = Math.max(event.getAxisValue(MotionEvent.AXIS_RTRIGGER), event.getAxisValue(MotionEvent.AXIS_GAS));
        float lt = Math.max(event.getAxisValue(MotionEvent.AXIS_LTRIGGER), event.getAxisValue(MotionEvent.AXIS_BRAKE));
        axes = 0;
        if (hatY < -0.5f) axes |= 1;
        if (hatY > 0.5f) axes |= 2;
        if (rt > 0.125f) axes |= 1024;
        if (lt > 0.125f) axes |= 16;
        if (hatX < -0.5f || x < -0.30f) axes |= 4;
        if (hatX > 0.5f || x > 0.30f) axes |= 8;
        publishInput();
        return true;
    }
    private native void setThermal(int status);
    private native void setBackground(boolean background);
    private volatile DisplayPipeline pipeline;
    private String displayStats(){
        DisplayPipeline p=pipeline;
        return p==null?"direct":p.stats();
    }
    native long frameCount();
    native int takePeak();
    private native long readBytes();
    private native long loadStats(boolean report,long elapsed,long cpu);
    private final Handler ui=new Handler(android.os.Looper.getMainLooper());
    private int dp(float n){return (int)(n*getResources().getDisplayMetrics().density+0.5f);}
    private void immersive(){
        getWindow().getDecorView().setSystemUiVisibility(5894);
        android.view.WindowManager.LayoutParams p=getWindow().getAttributes();
        p.layoutInDisplayCutoutMode=android.view.WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
        getWindow().setAttributes(p);
    }
    @Override public void onWindowFocusChanged(boolean focus){super.onWindowFocusChanged(focus);if(focus)immersive();else clearInput();}
    // Xbox-style touch overlay maps to the game's PC DirectInput keyboard.
    // It supports simultaneous pointers (steering plus accelerator/brake).
    private final class Pad extends View {
        final Paint p=new Paint(Paint.ANTI_ALIAS_FLAG);
        final boolean mirror=getIntent().getIntExtra("layout",0)==1;
        final float scale=new float[]{1,.84f,1.14f}[getIntent().getIntExtra("size",0)];
        final float[] x={.075f,.925f,.24f,.76f,.85f,.93f,.77f,.85f,.43f,.57f};
        final float[] y={.095f,.095f,.41f,.41f,.82f,.66f,.66f,.50f,.91f,.91f};
        final String[] names={"LT","RT","LB","RB","A","B","X","Y","VIEW","START"};
        final int[] bits={16,1024,4096,2048,128,256,32,64,512,128};
        final int[] tints={-1,-1,-1,-1,0xff80ffae,0xffff8889,0xff8ecaff,0xffffdb68,-1,-1};
        int mask=0;
        Pad(){
            super(ProbeActivity.this);
            setAlpha(new float[]{.7f,.45f,1}[getIntent().getIntExtra("opacity",0)]);
            p.setTextAlign(Paint.Align.CENTER);p.setTypeface(Typeface.DEFAULT_BOLD);
        }
        float pos(float f){return getWidth()*(mirror?1-f:f);}
        float radius(){return Math.min(getHeight()*.066f,getWidth()*.036f)*scale;}
        float wide(int i){return i>=4&&i<=7?radius():radius()*1.68f;}
        void button(Canvas c,float px,float py,float rx,float ry,String name,int bit,int tint){
            boolean held=(mask&bit)!=0;
            p.setStyle(Paint.Style.FILL);p.setColor(held?0xe74d6c85:0xba141323);
            c.drawRoundRect(px-rx,py-ry,px+rx,py+ry,ry,ry,p);
            p.setStyle(Paint.Style.STROKE);p.setStrokeWidth(dp(1));p.setColor(held?Color.WHITE:0x98ded7eb);
            c.drawRoundRect(px-rx,py-ry,px+rx,py+ry,ry,ry,p);
            p.setStyle(Paint.Style.FILL);p.setColor(tint);p.setTextSize(radius()*(name.length()>3?.69f:.91f));
            c.drawText(name,px,py-(p.ascent()+p.descent())*.5f,p);
        }
        @Override protected void onDraw(Canvas c){
            float h=getHeight(),r=radius(),cx=pos(.15f),cy=h*.71f,ring=h*.152f*scale;
            p.setStyle(Paint.Style.FILL);p.setColor(0x99151321);c.drawCircle(cx,cy,ring,p);
            p.setStyle(Paint.Style.STROKE);p.setStrokeWidth(dp(1));p.setColor(0x99ffffff);c.drawCircle(cx,cy,ring,p);
            p.setStyle(Paint.Style.FILL);p.setColor(0xe6f0e7f8);
            int dx=((mask&8)!=0?1:0)-((mask&4)!=0?1:0),dy=((mask&2)!=0?1:0)-((mask&1)!=0?1:0);
            float offset=ring*(dx*dy==0?.57f:.40f);
            c.drawCircle(cx+dx*offset,cy+dy*offset,ring*.38f,p);
            for(int i=0;i<bits.length;i++)
                button(c,pos(x[i]),y[i]*h,wide(i),i>=4&&i<=7?r:r*.76f,names[i],bits[i],tints[i]);
        }
        int hit(float px,float py){
            float h=getHeight(),r=radius();
            for(int i=0;i<bits.length;i++){
                float dx=px-pos(x[i]),dy=py-h*y[i];
                if(i>=4&&i<=7?Math.hypot(dx,dy)<r*1.24f:Math.abs(dx)<wide(i)*1.1f&&Math.abs(dy)<r)return bits[i];
            }
            float dx=px-pos(.15f),dy=py-h*.71f;
            if(Math.hypot(dx,dy)>h*.22f*scale)return 0;
            int m=0;
            if(Math.abs(dx)>h*.038f)m|=dx>0?8:4;
            if(Math.abs(dy)>h*.065f)m|=dy>0?2:1;
            return m;
        }
        @Override public boolean onTouchEvent(MotionEvent e){
            int action=e.getActionMasked(),m=0;
            if(action!=MotionEvent.ACTION_CANCEL&&action!=MotionEvent.ACTION_UP){
                for(int i=0;i<e.getPointerCount();i++)if(action!=MotionEvent.ACTION_POINTER_UP||i!=e.getActionIndex())m|=hit(e.getX(i),e.getY(i));
            }
            if(m!=mask){mask=m;publishInput();invalidate();}
            return true;
        }
    }
    private native void requestStop(int reason);
    private boolean started=false,finished=false,exportPending=false,savingZip=false;
    private android.os.PowerManager power;
    private android.os.PowerManager.OnThermalStatusChangedListener thermalListener;
    private String batteryTemperature(){
        try{
            Intent state=registerReceiver(null,new android.content.IntentFilter(Intent.ACTION_BATTERY_CHANGED));
            if(state!=null&&state.hasExtra(android.os.BatteryManager.EXTRA_TEMPERATURE))
                return String.format(java.util.Locale.US,"%.1f",state.getIntExtra(android.os.BatteryManager.EXTRA_TEMPERATURE,0)/10.0);
        }catch(RuntimeException ignored){}
        return "NA";
    }
    private void exportLog(){
        File log=new File(getFilesDir(),"cars-startup.txt");
        if(!log.isFile()){Toast.makeText(this,"Diagnóstico ainda não disponível",Toast.LENGTH_SHORT).show();return;}
        Intent i=new Intent(Intent.ACTION_CREATE_DOCUMENT);i.setType("application/zip");i.addCategory(Intent.CATEGORY_OPENABLE);i.putExtra(Intent.EXTRA_TITLE,"cars-diagnostico.zip");
        startActivityForResult(i,28);
    }
    @Override protected void onResume(){super.onResume();setBackground(false);immersive();}
    @Override protected void onPause(){clearInput();super.onPause();}
    @Override protected void onStop(){
        clearInput();
        if(started&&!finished){
            if(isFinishing())requestStop(21);
            else setBackground(true);
        }
        super.onStop();
    }
    @Override protected void onDestroy(){
        if(started&&!finished)requestStop(25);
        if(power!=null&&thermalListener!=null)power.removeThermalStatusListener(thermalListener);
        getSystemService(InputManager.class).unregisterInputDeviceListener(devices);
        super.onDestroy();
        // This activity runs in the dedicated :cars process. On leaving a
        // finished session, discard cached Vulkan linker namespaces/ICDs.
        // MainActivity and the exported diagnostic remain intact.
        if(started&&finished)android.os.Process.killProcess(android.os.Process.myPid());
    }
    private static String resultSummary(String report){int n=report.indexOf("\nChamadas API");return n<0?report:report.substring(0,n);}
    private static String summarize(File log) throws IOException {
        ArrayDeque<String> errors=new ArrayDeque<>(), files=new ArrayDeque<>(), tail=new ArrayDeque<>();
        long calls=0;
        try(BufferedReader in=new BufferedReader(new InputStreamReader(new FileInputStream(log),"UTF-8"))){
            String line;while((line=in.readLine())!=null){
                if(line.startsWith("[API]"))calls++;
                else if(line.startsWith("[CARS] Excecao")||line.startsWith("[DIALOG]")||line.startsWith("[ERRO]")||line.startsWith("[MEM-FAULT]")||line.startsWith("[STACK]")||line.startsWith("[EXIT]")||line.startsWith("[STOP]")||line.startsWith("[LIFECYCLE]")||line.startsWith("[THERMAL]")||line.contains("Estado na interrupção")||line.startsWith("[SEH]")||line.startsWith("[FALTA]")){
                    if(errors.size()==20)errors.removeFirst();errors.addLast(line);
                }else if(line.startsWith("[FILE]")||line.startsWith("[REG]")||line.startsWith("[SYNC]")||line.startsWith("[DRIVE]")||line.startsWith("[RESOURCE]")||line.startsWith("[WINDOW]")||line.startsWith("[SYSTEM]")||line.startsWith("[DEBUG]")||line.startsWith("[D3D9]")||line.startsWith("[GRAPHICS]")||line.contains("sem HLE")||line.contains("caminho não encontrado")){
                    if(files.size()==24)files.removeFirst();files.addLast(line);
                }
                if(tail.size()==8)tail.removeFirst();tail.addLast(line);
            }
        }
        StringBuilder out=new StringBuilder("Chamadas API registradas: "+calls+"\n\nFALHA / SAÍDA:\n");
        for(String l:errors)out.append(l).append('\n');
        out.append("\nARQUIVOS E IMPORTS:\n");for(String l:files)out.append(l).append('\n');
        out.append("\nFINAL DO LOG:\n");for(String l:tail)out.append(l).append('\n');
        out.append("\nLog completo: volte ao launcher e toque em Exportar último diagnóstico.");
        return out.toString();
    }
    @Override protected void onActivityResult(int request,int result,Intent data){
        super.onActivityResult(request,result,data);
        if(request!=28||result!=RESULT_OK||data==null||data.getData()==null)return;
        final android.net.Uri uri=data.getData();
        new Thread(()->{
            try{
                DiagnosticZip.write(getFilesDir(),getContentResolver().openOutputStream(uri));
                runOnUiThread(()->Toast.makeText(this,"Diagnóstico exportado",Toast.LENGTH_SHORT).show());
            }catch(Exception e){runOnUiThread(()->Toast.makeText(this,"Falha: "+e.getMessage(),Toast.LENGTH_LONG).show());}
        },"cars-log-export").start();
    }
    public void onCreate(Bundle b) {
        super.onCreate(b);
        if(!prepareRun(getIntent().getIntExtra("cap",30),getIntent().getBooleanExtra("eco",true))){Toast.makeText(this,"Execução anterior ainda está encerrando",Toast.LENGTH_LONG).show();finish();return;}
        getWindow().setFlags(android.view.WindowManager.LayoutParams.FLAG_FULLSCREEN,android.view.WindowManager.LayoutParams.FLAG_FULLSCREEN);
        getWindow().addFlags(android.view.WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        immersive();
        FrameLayout panel=new FrameLayout(this);
        panel.setBackgroundColor(0xff000000);
        SurfaceView surface=new SurfaceView(this);
        if(android.os.Build.VERSION.SDK_INT>=34)surface.setSurfaceLifecycle(SurfaceView.SURFACE_LIFECYCLE_FOLLOWS_ATTACHMENT);
        // Smaller internal framebuffer; Android scales the surface to fill the screen.
        int height=Math.max(480,getIntent().getIntExtra("height",720));
        final boolean fsr=getIntent().getBooleanExtra("fsr1",false)&&height<720;
        final boolean fg=getIntent().getBooleanExtra("framegen",false);
        final int internalWidth=((height*16/9)+1)&~1;
        final int refresh=Math.round(getWindowManager().getDefaultDisplay().getRefreshRate());
        surface.getHolder().setFixedSize(fsr?1280:internalWidth,fsr?720:height);
        panel.addView(surface,new FrameLayout.LayoutParams(-1,-1));
        getSystemService(InputManager.class).registerInputDeviceListener(devices,ui);
        pad=new Pad();panel.addView(pad,new FrameLayout.LayoutParams(-1,-1));
        if(getIntent().getIntExtra("layout",0)==2)pad.setVisibility(View.GONE);
        if(getIntent().getBooleanExtra("meter",true)){
            String gpu=getIntent().getStringExtra("gpu");
            RaceMeter meter=new RaceMeter(this,gpu==null?"GPU":gpu);
            int w=getResources().getDisplayMetrics().widthPixels;
            FrameLayout.LayoutParams fp=new FrameLayout.LayoutParams((int)(w*.34f),(int)(w*.104f),Gravity.TOP|Gravity.LEFT);
            fp.setMargins((int)(w*.15f),dp(4),0,0);panel.addView(meter,fp);
            meter.setOnClickListener(v -> new android.app.AlertDialog.Builder(this)
                .setTitle("Marcar fase no perfil")
                .setItems(new String[]{"Carregamento","Menu","Corrida","Vídeo"},(d,i)->markPhase(i)).show());
        }
        TextView text=new TextView(this);text.setTextColor(0xffffffff);text.setTextSize(12);text.setBackgroundColor(0x99000000);text.setPadding(dp(8),dp(4),dp(8),dp(4));text.setMaxLines(3);
        FrameLayout.LayoutParams tp=new FrameLayout.LayoutParams(-2,-2,Gravity.CENTER);panel.addView(text,tp);
        Button share=new Button(this);share.setText("ZIP");share.setTextSize(10);share.setPadding(0,0,0,0);share.setIncludeFontPadding(false);share.setSingleLine(false);share.setMaxLines(2);share.setGravity(android.view.Gravity.CENTER);share.setAlpha(.8f);
        android.graphics.drawable.GradientDrawable bg=new android.graphics.drawable.GradientDrawable();
        bg.setColor(0xbb181723);bg.setCornerRadius(dp(12));bg.setStroke(dp(1),0x77ffffff);share.setBackground(bg);
        FrameLayout.LayoutParams sp=new FrameLayout.LayoutParams(dp(76),dp(44),Gravity.TOP|Gravity.CENTER_HORIZONTAL);sp.setMargins(dp(116),dp(6),0,0);panel.addView(share,sp);
        setContentView(panel);
        text.setGravity(Gravity.CENTER);
        final long loadingStart=SystemClock.elapsedRealtime();
        ui.postDelayed(new Runnable(){
            long nextReport=5;
            final long cpuStart=android.os.Process.getElapsedCpuTime();
            public void run(){
                if(isDestroyed()||finished||exportPending||isFinishing())return;
                long frames=frameCount();
                long elapsed=SystemClock.elapsedRealtime()-loadingStart,sec=elapsed/1000;
                boolean report=sec>=nextReport||(frames>=5&&text.getVisibility()!=View.GONE);
                long stats=loadStats(report,elapsed,android.os.Process.getElapsedCpuTime()-cpuStart);
                if(report)nextReport=sec+5;
                if(frames>=5){
                    text.setVisibility(View.GONE);
                    if(savingZip){ui.postDelayed(this,1000);return;}
                    long kb=DiagnosticZip.bytes(getFilesDir())/1000;
                    share.setText(String.format(java.util.Locale.US,"ZIP\n%d KB",kb));
                    ui.postDelayed(this,1000);
                    return;
                }
                long packs=stats&0xffffffffL,millions=((stats>>>32)*1048576L)/1000000L;
                String stage=frames>0?"Preparando a cena":millions>0?"Iniciando o motor":"Iniciando Vulkan";
                text.setText(stage+"   •   "+sec+" s\n"+frames+" quadros   •   "+packs+" acessos a pacotes   •   "+millions+" mi de instruções");
                ui.postDelayed(this,500);
            }
        },500);
        share.setOnClickListener(v -> {
            if(finished){exportLog();return;}
            if(savingZip)return;
            final long read=readBytes();
            new android.app.AlertDialog.Builder(this)
                .setTitle("Diagnóstico da sessão")
                .setMessage(String.format(java.util.Locale.US,
                    "Lidos pelo jogo: %.2f MB (inclui repetições).\nLogs antes da compressão: %d KB.\nO ZIP contém apenas diagnósticos.",
                    read/1e6,DiagnosticZip.bytes(getFilesDir())/1000))
                .setNegativeButton("Cancelar",null)
                .setPositiveButton("Salvar em Downloads",(dialog,which)->{
                    savingZip=true;share.setEnabled(false);share.setText("Salvando…");
                    final String snapshot="tempo_ms\tquadros\tbytes_lidos\tbytes_logs\tbateria_c\testado_termico_android\texibicao\n"+
                        (SystemClock.elapsedRealtime()-loadingStart)+"\t"+frameCount()+"\t"+
                        readBytes()+"\t"+DiagnosticZip.bytes(getFilesDir())+"\t"+batteryTemperature()+"\t"+power.getCurrentThermalStatus()+"\t"+displayStats()+"\n";
                    new Thread(()->{
                        String message;
                        try{message="Salvo em Downloads/"+DiagnosticZip.saveLive(getApplicationContext(),snapshot);}
                        catch(Exception error){message="Falha ao salvar: "+error.getMessage()+". Use Exportar no launcher.";}
                        final String result=message;
                        runOnUiThread(()->{
                            savingZip=false;
                            if(!isDestroyed()){
                                share.setEnabled(true);share.setText(finished?"Exportar ZIP":"ZIP");
                                Toast.makeText(this,result,Toast.LENGTH_LONG).show();
                            }
                        });
                    },"cars-snapshot").start();
                })
                .setNeutralButton("Encerrar e exportar",(dialog,which)->{
                    if(finished){exportLog();return;}
                    exportPending=true;requestStop(22);share.setEnabled(false);
                    text.setVisibility(View.VISIBLE);text.setText("Preparando diagnóstico…");
                }).show();
        });
        power=(android.os.PowerManager)getSystemService(POWER_SERVICE);
        thermalListener=status->{
            setThermal(status);
            if(status>=android.os.PowerManager.THERMAL_STATUS_SEVERE&&!finished){
                requestStop(23);
                text.setVisibility(View.VISIBLE);text.setText("Proteção térmica: encerrando execução.");
            }
        };
        if(power!=null){
            power.addThermalStatusListener(getMainExecutor(),thermalListener);
            setThermal(power.getCurrentThermalStatus());
            if(power.getCurrentThermalStatus()>=android.os.PowerManager.THERMAL_STATUS_SEVERE)requestStop(23);
        }
        text.setText("Executando o início do Cars em ARM64…\n\nCarregando • proteção térmica ativa");
        surface.getHolder().addCallback(new SurfaceHolder.Callback(){
            public void surfaceCreated(SurfaceHolder holder){}
            public void surfaceChanged(SurfaceHolder holder,int format,int w,int h){
                if(started||finished||isFinishing())return;
                // Wait for the configured buffer geometry before DXVK enumerates modes.
                if(w<640||h<480){
                    holder.setFixedSize(fsr?1280:internalWidth,fsr?720:height);
                    ui.postDelayed(()->{
                        if(started||finished||isFinishing()||isDestroyed())return;
                        finished=true;
                        getWindow().clearFlags(android.view.WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
                        pad.setVisibility(View.GONE);
                        text.setText("Vídeo indisponível em "+w+" × "+h+". Volte ao launcher e selecione 720p.");
                    },3000);
                    return;
                }
                started=true;
                final Surface target=holder.getSurface();
                new Thread(() -> {
            String result;
            try {
                File log=new File(getFilesDir(),"cars-startup.txt");
                try(FileOutputStream out=new FileOutputStream(log)){out.write(("Cars Android v0.89 | "+internalWidth+"x"+height+" output="+w+"x"+h+" fsr1="+fsr+" fg="+fg+" | "+new java.util.Date()+" | "+android.os.Build.MODEL+" | Android "+android.os.Build.VERSION.RELEASE+"\n"+DiagnosticZip.exits(ProbeActivity.this)).getBytes("UTF-8"));}
                String mode=getIntent().getStringExtra("driver");if(mode==null)mode="system";
                File diagnostics=new File(getFilesDir(),"vulkan-run");
                if(!diagnostics.isDirectory()&&!diagnostics.mkdirs())throw new IOException("Pasta de diagnóstico");
                for(String file:new String[]{"vulkan.jsonl","cars_d3d9.log","d3d9.log","app_process64_d3d9.log","terminate.log","native-crash.txt","missing-blocks.tsv","missing-items.log"})new File(diagnostics,file).delete();
                String backend=getIntent().getStringExtra("backend");if(backend==null)backend="modern";
                Surface producer=target;
                if(fsr||fg){
                    pipeline=new DisplayPipeline(getApplicationContext(),internalWidth,height,w,h,refresh,fsr,fg,()->requestStop(24));
                    try{producer=pipeline.start(target);}
                    catch(Exception e){
                        throw new IOException("Falha nos efeitos de vídeo. Desative FSR e FrameGen no launcher. "+e.getCause(),e);
                    }
                }
                result=runProbe(getIntent().getStringExtra("game"),log.getAbsolutePath(),producer,getApplicationInfo().nativeLibraryDir,prepareDriver(mode),mode,diagnostics.getAbsolutePath(),backend,getIntent().getBooleanExtra("collectMissing",false));
                result+="\n"+summarize(log);
            }
            catch(Throwable e) {result="Falha ao executar sonda: "+e;}
            finally{
                if(pipeline!=null){
                    try(FileOutputStream out=new FileOutputStream(new File(getFilesDir(),"cars-startup.txt"),true)){
                        out.write(("\n[DISPLAY] "+displayStats()+"\n").getBytes("UTF-8"));
                    }catch(IOException ignored){}
                    pipeline.close();
                }
            }
            final String report="Cars Android — teste de inicialização\n"+android.os.Build.MODEL+" / Android "+android.os.Build.VERSION.RELEASE+"\n\n"+result;

            runOnUiThread(() -> {
                finished=true;
                getWindow().clearFlags(android.view.WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
                if(isDestroyed()){android.os.Process.killProcess(android.os.Process.myPid());return;}
                if(isFinishing())return;
                clearInput();pad.setVisibility(View.GONE);text.setVisibility(View.VISIBLE);text.setText(resultSummary(report));share.setText("Exportar ZIP");share.setEnabled(true);
                if(report.contains("GUEST-ERROR:")){
                    new android.app.AlertDialog.Builder(ProbeActivity.this)
                        .setTitle("Instrução do jogo ainda não suportada")
                        .setMessage("A execução do convidado foi interrompida. O aplicativo continua aberto. Exporte o ZIP para identificar a instrução e continuar a correção.")
                        .setPositiveButton("Exportar ZIP",(dialog,which)->exportLog())
                        .setNegativeButton("Voltar ao relatório",null).show();
                }
                if(exportPending){exportPending=false;exportLog();}
            });
        },"cars-runtime").start();
            }
            public void surfaceDestroyed(SurfaceHolder h){if(started&&!finished)requestStop(24);}
        });
    }
}
