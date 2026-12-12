package org.contatg.carsrecomp.carsprobe;
import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.os.Environment;
import android.provider.Settings;
import android.widget.*;
import android.view.*;
import android.graphics.*;
import android.graphics.drawable.GradientDrawable;
import java.io.*;

public class MainActivity extends Activity {
    EditText folder; TextView status; Spinner drivers; String[] driverIds;
    private static String sha256(File f) throws Exception{
        java.security.MessageDigest md=java.security.MessageDigest.getInstance("SHA-256");
        try(InputStream in=new FileInputStream(f)){byte[] buf=new byte[65536];int n;while((n=in.read(buf))!=-1)md.update(buf,0,n);}
        StringBuilder hex=new StringBuilder();for(byte b:md.digest())hex.append(String.format(java.util.Locale.ROOT,"%02x",b&255));return hex.toString();
    }
    private String gpuName(){
        android.opengl.EGLDisplay display=android.opengl.EGL14.eglGetDisplay(android.opengl.EGL14.EGL_DEFAULT_DISPLAY);
        if(display==android.opengl.EGL14.EGL_NO_DISPLAY||!android.opengl.EGL14.eglInitialize(display,null,0,null,0))return "";
        android.opengl.EGLContext ctx=android.opengl.EGL14.EGL_NO_CONTEXT;
        android.opengl.EGLSurface surf=android.opengl.EGL14.EGL_NO_SURFACE;
        try{
            android.opengl.EGLConfig[] configs=new android.opengl.EGLConfig[1];int[] count=new int[1];
            int[] attr={android.opengl.EGL14.EGL_RENDERABLE_TYPE,android.opengl.EGL14.EGL_OPENGL_ES2_BIT,android.opengl.EGL14.EGL_SURFACE_TYPE,android.opengl.EGL14.EGL_PBUFFER_BIT,android.opengl.EGL14.EGL_NONE};
            if(!android.opengl.EGL14.eglChooseConfig(display,attr,0,configs,0,1,count,0)||count[0]==0)return "";
            ctx=android.opengl.EGL14.eglCreateContext(display,configs[0],android.opengl.EGL14.EGL_NO_CONTEXT,new int[]{android.opengl.EGL14.EGL_CONTEXT_CLIENT_VERSION,2,android.opengl.EGL14.EGL_NONE},0);
            surf=android.opengl.EGL14.eglCreatePbufferSurface(display,configs[0],new int[]{android.opengl.EGL14.EGL_WIDTH,1,android.opengl.EGL14.EGL_HEIGHT,1,android.opengl.EGL14.EGL_NONE},0);
            if(ctx==android.opengl.EGL14.EGL_NO_CONTEXT||surf==android.opengl.EGL14.EGL_NO_SURFACE||!android.opengl.EGL14.eglMakeCurrent(display,surf,surf,ctx))return "";
            String name=android.opengl.GLES20.glGetString(android.opengl.GLES20.GL_RENDERER);return name==null?"":name;
        }finally{
            android.opengl.EGL14.eglMakeCurrent(display,android.opengl.EGL14.EGL_NO_SURFACE,android.opengl.EGL14.EGL_NO_SURFACE,android.opengl.EGL14.EGL_NO_CONTEXT);
            if(surf!=android.opengl.EGL14.EGL_NO_SURFACE)android.opengl.EGL14.eglDestroySurface(display,surf);
            if(ctx!=android.opengl.EGL14.EGL_NO_CONTEXT)android.opengl.EGL14.eglDestroyContext(display,ctx);
            android.opengl.EGL14.eglTerminate(display);android.opengl.EGL14.eglReleaseThread();
        }
    }
    int dp(int n){return Math.round(n*getResources().getDisplayMetrics().density);}
    GradientDrawable box(int color,int radius){
        GradientDrawable bg=new GradientDrawable();bg.setColor(color);bg.setCornerRadius(dp(radius));return bg;
    }
    LinearLayout card(LinearLayout parent,String title){
        LinearLayout group=new LinearLayout(this);group.setOrientation(1);group.setPadding(dp(16),dp(13),dp(16),dp(14));
        group.setBackground(box(0xff192333,18));
        LinearLayout.LayoutParams lp=new LinearLayout.LayoutParams(-1,-2);lp.topMargin=dp(12);parent.addView(group,lp);
        TextView name=new TextView(this);name.setText(title);name.setTextColor(0xffffb466);name.setTextSize(13);
        name.setTypeface(Typeface.DEFAULT_BOLD);name.setLetterSpacing(.09f);group.addView(name);
        return group;
    }
    Spinner choice(LinearLayout panel,String[] options,String key,int def){
        Spinner s=new Spinner(this);
        s.setAdapter(new ArrayAdapter<>(this,android.R.layout.simple_spinner_dropdown_item,options));
        s.setSelection(getPreferences(0).getInt(key,def));panel.addView(s,-1,dp(46));return s;
    }
    Button action(String name,boolean primary){
        Button b=new Button(this);b.setAllCaps(false);b.setText(name);b.setTextSize(primary?18:14);
        b.setTypeface(Typeface.DEFAULT_BOLD);b.setTextColor(Color.WHITE);
        b.setBackground(box(primary?0xffdc3928:0xff2a394e,14));
        b.setOnTouchListener((v,e)->{v.setAlpha(e.getAction()==MotionEvent.ACTION_DOWN?.74f:1f);return false;});
        return b;
    }
    class Banner extends View{
        Banner(){super(MainActivity.this);setContentDescription("Cars • ARM64 • Vulkan");}
        protected void onDraw(Canvas c){
            float w=getWidth(),h=getHeight();Paint p=new Paint(Paint.ANTI_ALIAS_FLAG);
            c.save();c.clipRect(0,0,w,h);
            p.setShader(new LinearGradient(0,0,w,h,0xff641b32,0xfff65c2f,Shader.TileMode.CLAMP));
            c.drawRoundRect(0,0,w,h,dp(22),dp(22),p);p.setShader(null);
            p.setColor(0xffffc974);c.drawCircle(w*.78f,h*.43f,h*.26f,p);
            for(int i=0;i<2;i++){
                c.save();c.translate(w*.55f,h*(.77f+.15f*i));c.scale(w*.42f,h*.5f);
                Path cliff=new Path();cliff.moveTo(0,0);cliff.lineTo(.16f,-.11f);cliff.lineTo(.23f,-.5f);
                cliff.lineTo(.39f,-.5f);cliff.lineTo(.44f,-.18f);cliff.lineTo(.69f,-.12f);
                cliff.lineTo(.74f,-.72f);cliff.lineTo(.89f,-.72f);cliff.lineTo(.93f,-.09f);cliff.lineTo(1,0);cliff.close();
                p.setColor(i==0?0xffb43a30:0xff692434);c.drawPath(cliff,p);c.restore();
            }
            p.setColor(Color.WHITE);p.setTypeface(Typeface.create("sans-serif-black",Typeface.ITALIC));
            p.setTextSize(Math.min(h*.44f,w*.17f));c.drawText("CARS",w*.06f,h*.63f,p);
            p.setTypeface(Typeface.DEFAULT_BOLD);p.setTextSize(h*.085f);
            c.drawText("ARM64    /    VULKAN",w*.07f,h*.82f,p);
            for(int i=0;i<12;i++)for(int j=0;j<2;j++)if((i+j)%2==0){
                float d=h*.05f,x=w*.07f+d*i,y=h*.11f+d*j;c.drawRect(x,y,x+d,y+d,p);
            }
            c.restore();
        }
    }
    public void onCreate(Bundle b){
        super.onCreate(b);
        getWindow().setStatusBarColor(0xff0e1521);getWindow().setNavigationBarColor(0xff0e1521);
        ScrollView scroll=new ScrollView(this);scroll.setBackgroundColor(0xff0e1521);
        scroll.setOnApplyWindowInsetsListener((v,insets)->{
            android.graphics.Insets safe=insets.getInsets(WindowInsets.Type.systemBars()|WindowInsets.Type.displayCutout());
            v.setPadding(safe.left,safe.top,safe.right,safe.bottom);return insets;
        });
        LinearLayout root=new LinearLayout(this);root.setOrientation(1);root.setPadding(dp(16),dp(12),dp(16),dp(24));scroll.addView(root);
        root.addView(new Banner(),-1,dp(134));
        status=new TextView(this);status.setText("Selecione a pasta que contém Cars.exe e Data.");
        status.setTextColor(0xffccd8e9);status.setPadding(dp(5),dp(12),0,dp(12));root.addView(status);
        Button run=action("▶    Iniciar jogo",true);root.addView(run,-1,dp(56));
        LinearLayout files=card(root,"01    INSTALAÇÃO");
        folder=new EditText(this);folder.setSingleLine(true);folder.setTextSize(14);
        folder.setText(getPreferences(0).getString("folder","/storage/emulated/0/Download/Cars"));files.addView(folder);
        Button access=action("Permitir acesso aos arquivos",false);files.addView(access,-1,dp(44));
        LinearLayout panel=card(root,"02    GRÁFICOS");
        access.setOnClickListener(v->{try{startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,Uri.parse("package:"+getPackageName())));}catch(Exception e){startActivity(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION));}});
        String gpu=gpuName();String lower=gpu.toLowerCase(java.util.Locale.ROOT);
        boolean mali=lower.contains("mali")||lower.contains("immortalis");
        boolean adreno=!mali&&(lower.contains("adreno")||new File("/dev/kgsl-3d0").exists());
        driverIds=adreno?new String[]{"gen8","system","r5"}:mali?new String[]{"system","panvk"}:new String[]{"system"};
        String[] labels=adreno?new String[]{"Turnip Gen8 V36 (experimental)","Vulkan do sistema","Turnip R5 (experimental)"}:mali?new String[]{"Vulkan do sistema","PanVK Kbase RC3 lowmem (experimental)"}:new String[]{"Vulkan do sistema"};
        TextView detected=new TextView(this);detected.setText("GPU: "+(gpu.isEmpty()?"não identificada":gpu));panel.addView(detected);
        drivers=new Spinner(this);
        ArrayAdapter<String> adapter=new ArrayAdapter<>(this,android.R.layout.simple_spinner_dropdown_item,labels);
        drivers.setAdapter(adapter);panel.addView(drivers);
        String saved=getPreferences(0).getString("driver",driverIds[0]);
        for(int i=0;i<driverIds.length;i++)if(driverIds[i].equals(saved))drivers.setSelection(i);
        // Preserve previous 480/540/720 selections. Replace the undersized
        // 360p surface with 720p so DXVK can expose PC display modes.
        int oldQuality=getPreferences(0).getInt("quality",3);
        int initial=oldQuality==0?0:oldQuality==2?1:2;
        Spinner quality=choice(panel,new String[]{"480p  ·  Equilibrado","540p  ·  Qualidade","720p  ·  Alta definição"},"videoMode",initial);
        Spinner cap=choice(panel,new String[]{"30 FPS  ·  Estável","60 FPS  ·  Desempenho"},"cap",0);
        CheckBox upscale=new CheckBox(this);
        upscale.setText("FSR 1 · saída 720p (EASU + RCAS)");
        upscale.setChecked(getPreferences(0).getBoolean("fsr1",false));
        panel.addView(upscale);
        CheckBox framegen=new CheckBox(this);
        framegen.setText("FrameGen experimental · 24 FPS ou mais, com folga na tela");
        framegen.setChecked(getPreferences(0).getBoolean("framegen",false));
        panel.addView(framegen);
        TextView explain=new TextView(this);
        explain.setText("FSR 1 amplia 480p ou 540p. FrameGen pode aumentar a latência e o consumo. O medidor mostra os FPS reais.");
        panel.addView(explain);
        try{
            java.util.List<String> shaders=java.util.Arrays.asList(getAssets().list("display"));
            if(!shaders.contains("easu.frag")||!shaders.contains("rcas.frag")||
               !shaders.contains("mid.frag")||!shaders.contains("motion.frag"))throw new java.io.IOException();
        }catch(java.io.IOException missing){
            upscale.setChecked(false);framegen.setChecked(false);
            upscale.setVisibility(View.GONE);framegen.setVisibility(View.GONE);
            explain.setVisibility(View.GONE);
        }
        final boolean legacyAvailable=new File(getApplicationInfo().nativeLibraryDir,"libdxvk_d3d9_legacy.so").isFile();
        Spinner renderer=new Spinner(this);
        renderer.setAdapter(new ArrayAdapter<>(this,android.R.layout.simple_spinner_dropdown_item,legacyAvailable?new String[]{"DXVK 3.1.1 (Vulkan 1.3)","DXVK 1.9.2b (experimental)"}:new String[]{"DXVK 3.1.1 (Vulkan 1.3)"}));
        panel.addView(renderer);
        LinearLayout touch=card(root,"03    CONTROLES");
        Spinner layout=choice(touch,new String[]{"Direção à esquerda","Direção à direita","Somente controle físico"},"layout",0);
        Spinner size=choice(touch,new String[]{"Botões médios","Botões pequenos","Botões grandes"},"size",0);
        Spinner opacity=choice(touch,new String[]{"Opacidade 70%","Opacidade 45%","Opacidade 100%"},"opacity",0);
        TextView guide=new TextView(this);guide.setText("RT  Acelerar    •    LT  Frear e dar ré\nX  Turbo    •    Y  Derrapar    •    RB  Freio de mão");touch.addView(guide);
        LinearLayout diag=card(root,"04    TELEMETRIA");
        CheckBox eco=new CheckBox(this);
        eco.setText("Aliviar CPU · pode aumentar o tempo de carga e reduzir FPS");
        eco.setChecked(getPreferences(0).getBoolean("eco",true));
        diag.addView(eco);
        CheckBox meter=new CheckBox(this);meter.setText("Medidor de desempenho");meter.setChecked(getPreferences(0).getBoolean("meter",true));diag.addView(meter);
        CheckBox collect=new CheckBox(this);collect.setText("Coletar instruções e chamadas ausentes");diag.addView(collect);
        run.setOnClickListener(v->{
            if(!Environment.isExternalStorageManager()){status.setText("Conceda acesso aos arquivos.");return;}
            String selected=folder.getText().toString().trim();
            run.setEnabled(false);status.setText("Conferindo a instalação…");
            new Thread(()->{
            try{
                File dir=new File(selected).getCanonicalFile();
                File exe=null;File[] children=dir.listFiles();if(children!=null)for(File f:children)if(f.isFile()&&f.getName().equalsIgnoreCase("Cars.exe")){exe=f;break;}
                if(exe==null)throw new IOException("Cars.exe não encontrado");
                try(RandomAccessFile f=new RandomAccessFile(exe,"r")){if(f.length()<64||f.readUnsignedShort()!=0x4d5a)throw new IOException("PE inválido");}
                if(BuildInput.AOT&&!sha256(exe).equals(BuildInput.SHA256))throw new IOException("O Cars.exe não corresponde ao código AOT desta build. Recompile com a cópia correta.");
                String gamePath=exe.getCanonicalPath();
                runOnUiThread(()->{
                if(isFinishing()||isDestroyed())return;
                run.setEnabled(true);status.setText("Instalação verificada");
                if(!hasWindowFocus())return;
                getPreferences(0).edit().putString("folder",dir.getAbsolutePath()).apply();
                String driver=driverIds[drivers.getSelectedItemPosition()];
                getPreferences(0).edit().putString("driver",driver)
                    .putInt("cap",cap.getSelectedItemPosition()).putInt("videoMode",quality.getSelectedItemPosition()).putInt("layout",layout.getSelectedItemPosition())
                    .putInt("opacity",opacity.getSelectedItemPosition()).putInt("size",size.getSelectedItemPosition())
                    .putBoolean("fsr1",upscale.isChecked()).putBoolean("framegen",framegen.isChecked())
                    .putBoolean("eco",eco.isChecked()).putBoolean("meter",meter.isChecked()).apply();
                startActivity(new Intent(this,ProbeActivity.class).putExtra("eco",eco.isChecked()).putExtra("meter",meter.isChecked())
                    .putExtra("fsr1",upscale.isChecked()).putExtra("framegen",framegen.isChecked())
                    .putExtra("gpu",gpu.isEmpty()?"GPU":gpu).putExtra("layout",layout.getSelectedItemPosition())
                    .putExtra("opacity",opacity.getSelectedItemPosition()).putExtra("size",size.getSelectedItemPosition())
                    .putExtra("cap",cap.getSelectedItemPosition()==1?60:30)
                    .putExtra("height",new int[]{480,540,720}[quality.getSelectedItemPosition()])
                    .putExtra("collectMissing",collect.isChecked()).putExtra("game",gamePath).putExtra("driver",driver).putExtra("backend",renderer.getSelectedItemPosition()==1?"legacy":"modern"));
                });
            }catch(Exception e){runOnUiThread(()->{run.setEnabled(true);status.setText("Falha: "+e.getMessage());});}
            },"cars-install-check").start();
        });
        Button logs=action("Exportar diagnóstico ZIP",false);diag.addView(logs,-1,dp(46));
        logs.setOnClickListener(v->{
            if(!new File(getFilesDir(),"cars-startup.txt").isFile()){status.setText("Nenhum diagnóstico salvo.");return;}
            Intent i=new Intent(Intent.ACTION_CREATE_DOCUMENT);i.setType("application/zip");i.addCategory(Intent.CATEGORY_OPENABLE);i.putExtra(Intent.EXTRA_TITLE,"cars-diagnostico.zip");startActivityForResult(i,2);
        });
        setContentView(scroll);
    }
    protected void onActivityResult(int request,int result,Intent data){
        super.onActivityResult(request,result,data);
        if(request!=2||result!=RESULT_OK||data==null||data.getData()==null)return;
        final Uri uri=data.getData();
        new Thread(()->{
            try{DiagnosticZip.write(getFilesDir(),getContentResolver().openOutputStream(uri));
                runOnUiThread(()->status.setText("Diagnóstico exportado. Envie o ZIP."));
            }catch(Exception e){runOnUiThread(()->status.setText("Falha: "+e.getMessage()));}
        },"cars-log-export").start();
    }
}
