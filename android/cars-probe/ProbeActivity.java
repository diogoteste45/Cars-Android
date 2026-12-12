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
    private native boolean prepareRun();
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
    private native long frameCount();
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
    private final class Pad extends View{
        final Paint paint=new Paint(Paint.ANTI_ALIAS_FLAG);
        final float[] x={.17f,.17f,.10f,.24f,.12f,.85f,.74f,.85f,.95f,.50f,.61f,.85f,.73f};
        final float[] y={.56f,.84f,.70f,.70f,.25f,.24f,.69f,.86f,.69f,.11f,.11f,.52f,.24f};
        final String[] label={"▲","▼","◀","▶","LT","RB","X","A","B","☰","VIEW","Y","LB"};
        final int[] bits={1,2,4,8,16,2048,32,128,256,128,512,64,4096};
        int mask=0;
        Pad(){super(ProbeActivity.this);setFocusable(false);}
        float radius(){return getHeight()*.087f;}
        @Override protected void onDraw(Canvas c){
            float w=getWidth(),h=getHeight(),r=radius();
            paint.setColor(0x7730353b);c.drawCircle(w*.17f,h*.70f,h*.21f,paint);
            for(int i=0;i<x.length;i++){
                float px=w*x[i],py=h*y[i];
                paint.setColor((mask&bits[i])!=0?0xcc62b44c:0x99222930);
                c.drawCircle(px,py,r,paint);
                paint.setStyle(Paint.Style.STROKE);paint.setStrokeWidth(dp(1.5f));paint.setColor(0xaaffffff);c.drawCircle(px,py,r,paint);paint.setStyle(Paint.Style.FILL);
                paint.setColor(0xffeeeeee);paint.setTextSize(r*.8f);paint.setTextAlign(Paint.Align.CENTER);c.drawText(label[i],px,py-(paint.ascent()+paint.descent())/2,paint);
            }
            // Preset 1 uses Space for gas. Up and Down remain independent.
            float px=w*.95f,py=h*.42f;paint.setColor((mask&1024)!=0?0xcc62b44c:0x99222930);c.drawRoundRect(px-r,py-r,px+r,py+r,r*.5f,r*.5f,paint);
            paint.setColor(0xffeeeeee);paint.setTextSize(r*.75f);c.drawText("RT",px,py-(paint.ascent()+paint.descent())/2,paint);
        }
        int hit(float px,float py){
            float w=getWidth(),h=getHeight(),r=radius()*1.25f;
            if(Math.abs(px-w*.95f)<r&&Math.abs(py-h*.42f)<r)return 1024;
            if(Math.hypot(px-w*.17f,py-h*.70f)<h*.22f){
                float dx=px-w*.17f,dy=py-h*.70f;int m=0;
                if(dx>h*.045f)m|=8;if(dx< -h*.045f)m|=4;
                if(dy>h*.045f)m|=2;if(dy< -h*.045f)m|=1;return m;
            }
            for(int i=4;i<x.length;i++)if(Math.hypot(px-w*x[i],py-h*y[i])<r)return bits[i];
            return 0;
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
    private boolean started=false,finished=false,exportPending=false;
    private android.os.PowerManager power;
    private android.os.PowerManager.OnThermalStatusChangedListener thermalListener;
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
                else if(line.startsWith("[DIALOG]")||line.startsWith("[ERRO]")||line.startsWith("[MEM-FAULT]")||line.startsWith("[STACK]")||line.startsWith("[EXIT]")||line.startsWith("[STOP]")||line.startsWith("[LIFECYCLE]")||line.startsWith("[THERMAL]")||line.contains("Estado na interrupção")||line.startsWith("[SEH]")||line.startsWith("[FALTA]")){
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
        if(!prepareRun()){Toast.makeText(this,"Execução anterior ainda está encerrando",Toast.LENGTH_LONG).show();finish();return;}
        getWindow().setFlags(android.view.WindowManager.LayoutParams.FLAG_FULLSCREEN,android.view.WindowManager.LayoutParams.FLAG_FULLSCREEN);
        getWindow().addFlags(android.view.WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        immersive();
        FrameLayout panel=new FrameLayout(this);
        panel.setBackgroundColor(0xff000000);
        SurfaceView surface=new SurfaceView(this);
        if(android.os.Build.VERSION.SDK_INT>=34)surface.setSurfaceLifecycle(SurfaceView.SURFACE_LIFECYCLE_FOLLOWS_ATTACHMENT);
        // Smaller internal framebuffer; Android scales the surface to fill the screen.
        surface.getHolder().setFixedSize(960,540);
        panel.addView(surface,new FrameLayout.LayoutParams(-1,-1));
        getSystemService(InputManager.class).registerInputDeviceListener(devices,ui);
        pad=new Pad();panel.addView(pad,new FrameLayout.LayoutParams(-1,-1));
        TextView fps=new TextView(this);fps.setTextColor(0xffb8ff90);fps.setTextSize(13);fps.setPadding(dp(8),dp(4),dp(8),dp(4));fps.setBackgroundColor(0x99000000);
        FrameLayout.LayoutParams fp=new FrameLayout.LayoutParams(-2,-2,Gravity.TOP|Gravity.LEFT);fp.setMargins(dp(12),dp(8),0,0);panel.addView(fps,fp);
        TextView text=new TextView(this);text.setTextColor(0xffffffff);text.setTextSize(12);text.setBackgroundColor(0x99000000);text.setPadding(dp(8),dp(4),dp(8),dp(4));text.setMaxLines(3);
        FrameLayout.LayoutParams tp=new FrameLayout.LayoutParams(-2,-2,Gravity.BOTTOM|Gravity.CENTER_HORIZONTAL);panel.addView(text,tp);
        Button share=new Button(this);share.setText("LOG");share.setTextSize(11);share.setAlpha(.8f);
        FrameLayout.LayoutParams sp=new FrameLayout.LayoutParams(dp(76),dp(44),Gravity.TOP|Gravity.RIGHT);sp.setMargins(0,dp(8),dp(12),0);panel.addView(share,sp);
        setContentView(panel);
        ui.post(new Runnable(){
            long last=frameCount(),time=SystemClock.elapsedRealtime();
            public void run(){
                if(isDestroyed())return;
                long now=SystemClock.elapsedRealtime(),frames=frameCount();
                double rate=(frames-last)*1000.0/Math.max(1,now-time);
                fps.setText(String.format(java.util.Locale.US,"%.1f FPS · 540p",rate));
                last=frames;time=now;
                if(!finished)ui.postDelayed(this,1000);
            }
        });
        share.setOnClickListener(v -> {
            if(finished){exportLog();return;}
            exportPending=true;requestStop(22);share.setEnabled(false);
            text.setText("Encerrando o runtime para exportar o diagnóstico sem perder a superfície Vulkan.");
        });
        power=(android.os.PowerManager)getSystemService(POWER_SERVICE);
        thermalListener=status->{
            setThermal(status);
            if(status>=android.os.PowerManager.THERMAL_STATUS_SEVERE&&!finished){
                requestStop(23);
                text.setText("Proteção térmica: encerrando execução.");
            }
        };
        if(power!=null){
            power.addThermalStatusListener(getMainExecutor(),thermalListener);
            setThermal(power.getCurrentThermalStatus());
            if(power.getCurrentThermalStatus()>=android.os.PowerManager.THERMAL_STATUS_SEVERE)requestStop(23);
        }
        text.setText("Executando o início do Cars em ARM64…\n\nCarregando • proteção térmica ativa");
        surface.getHolder().addCallback(new SurfaceHolder.Callback(){
            public void surfaceCreated(SurfaceHolder holder){
                if(started)return;
                started=true;
                final Surface target=holder.getSurface();
                new Thread(() -> {
            String result;
            try {
                File log=new File(getFilesDir(),"cars-startup.txt");
                try(FileOutputStream out=new FileOutputStream(log)){out.write(("Cars Android v0.36 | "+new java.util.Date()+" | "+android.os.Build.MODEL+" | Android "+android.os.Build.VERSION.RELEASE+"\n"+DiagnosticZip.exits(ProbeActivity.this)).getBytes("UTF-8"));}
                String mode=getIntent().getStringExtra("driver");if(mode==null)mode="system";
                File diagnostics=new File(getFilesDir(),"vulkan-run");
                if(!diagnostics.isDirectory()&&!diagnostics.mkdirs())throw new IOException("Pasta de diagnóstico");
                for(String file:new String[]{"vulkan.jsonl","cars_d3d9.log","d3d9.log","app_process64_d3d9.log","terminate.log","native-crash.txt","missing-blocks.tsv","missing-items.log"})new File(diagnostics,file).delete();
                String backend=getIntent().getStringExtra("backend");if(backend==null)backend="modern";
                result=runProbe(getIntent().getStringExtra("game"),log.getAbsolutePath(),target,getApplicationInfo().nativeLibraryDir,prepareDriver(mode),mode,diagnostics.getAbsolutePath(),backend,getIntent().getBooleanExtra("collectMissing",false));
                result+="\n"+summarize(log);
            }
            catch(Throwable e) {result="Falha ao executar sonda: "+e;}
            final String report="Cars Android — teste de inicialização\n"+android.os.Build.MODEL+" / Android "+android.os.Build.VERSION.RELEASE+"\n\n"+result;

            runOnUiThread(() -> {
                finished=true;
                getWindow().clearFlags(android.view.WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
                if(isDestroyed()){android.os.Process.killProcess(android.os.Process.myPid());return;}
                if(isFinishing())return;
                clearInput();pad.setVisibility(View.GONE);text.setText(resultSummary(report));share.setText("Exportar ZIP");share.setEnabled(true);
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
            public void surfaceChanged(SurfaceHolder h,int f,int w,int height){}
            public void surfaceDestroyed(SurfaceHolder h){if(started&&!finished)requestStop(24);}
        });
    }
}
