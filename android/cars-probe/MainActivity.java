package org.contatg.carsrecomp.carsprobe;
import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.os.Environment;
import android.provider.Settings;
import android.widget.*;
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
    public void onCreate(Bundle b){
        super.onCreate(b);
        LinearLayout panel=new LinearLayout(this);panel.setOrientation(1);panel.setPadding(24,32,24,24);
        status=new TextView(this);status.setText("Cars • "+(BuildInput.AOT?"AOT ARM64 (sem Unicorn)":"Diagnóstico Unicorn")+" / Vulkan\nUse a instalação completa do jogo de PC. Nada será enviado.");panel.addView(status);
        folder=new EditText(this);folder.setSingleLine(true);folder.setText(getPreferences(0).getString("folder","/storage/emulated/0/Download/Cars"));panel.addView(folder);
        Button access=new Button(this);access.setText("Permitir acesso aos arquivos");panel.addView(access);
        access.setOnClickListener(v->{try{startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,Uri.parse("package:"+getPackageName())));}catch(Exception e){startActivity(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION));}});
        String gpu=gpuName();String lower=gpu.toLowerCase(java.util.Locale.ROOT);
        boolean mali=lower.contains("mali")||lower.contains("immortalis");
        boolean redmi610="25062RN2DL".equalsIgnoreCase(android.os.Build.MODEL);
        boolean adreno=!mali&&(redmi610||lower.contains("adreno")||new File("/dev/kgsl-3d0").exists());
        driverIds=adreno?new String[]{"gen8","system","r5"}:mali?new String[]{"system","panvk"}:new String[]{"system"};
        String[] labels=adreno?new String[]{"Turnip Gen8 V36 (experimental)","Vulkan do sistema","Turnip R5 (experimental)"}:mali?new String[]{"Vulkan do sistema","PanVK Kbase RC3 lowmem (experimental)"}:new String[]{"Vulkan do sistema"};
        TextView detected=new TextView(this);detected.setText("GPU: "+(gpu.isEmpty()?"não identificada":gpu));panel.addView(detected);
        drivers=new Spinner(this);
        ArrayAdapter<String> adapter=new ArrayAdapter<>(this,android.R.layout.simple_spinner_dropdown_item,labels);
        drivers.setAdapter(adapter);panel.addView(drivers);
        String saved=getPreferences(0).getString(redmi610?"driver_v2":"driver",driverIds[0]);
        for(int i=0;i<driverIds.length;i++)if(driverIds[i].equals(saved))drivers.setSelection(i);
        TextView warning=new TextView(this);warning.setText("DXVK 3.1.1 exige Vulkan 1.3 e recursos adicionais. PanVK RC3 lowmem foi retestado no Mali-G615; outros modelos não foram validados neste app.");panel.addView(warning);
        final boolean legacyAvailable=new File(getApplicationInfo().nativeLibraryDir,"libdxvk_d3d9_legacy.so").isFile();
        Spinner renderer=new Spinner(this);
        renderer.setAdapter(new ArrayAdapter<>(this,android.R.layout.simple_spinner_dropdown_item,legacyAvailable?new String[]{"DXVK 3.1.1 (Vulkan 1.3)","DXVK 1.9.2b (experimental)"}:new String[]{"DXVK 3.1.1 (Vulkan 1.3)"}));
        panel.addView(renderer);
        if(!legacyAvailable){TextView legacyNotice=new TextView(this);legacyNotice.setText("DXVK 1.9.2b ainda não está empacotado.");panel.addView(legacyNotice);}
        Button run=new Button(this);run.setText("Executar com Vulkan");panel.addView(run);
        run.setOnClickListener(v->{
            if(!Environment.isExternalStorageManager()){status.setText("Conceda acesso aos arquivos.");return;}
            try{
                File dir=new File(folder.getText().toString().trim()).getCanonicalFile();
                File exe=null;File[] children=dir.listFiles();if(children!=null)for(File f:children)if(f.isFile()&&f.getName().equalsIgnoreCase("Cars.exe")){exe=f;break;}
                if(exe==null)throw new IOException("Cars.exe não encontrado");
                try(RandomAccessFile f=new RandomAccessFile(exe,"r")){if(f.length()<64||f.readUnsignedShort()!=0x4d5a)throw new IOException("PE inválido");}
                if(BuildInput.AOT&&!sha256(exe).equals(BuildInput.SHA256))throw new IOException("O Cars.exe não corresponde ao código AOT desta build. Recompile com a cópia correta.");
                getPreferences(0).edit().putString("folder",dir.getAbsolutePath()).apply();
                String driver=driverIds[drivers.getSelectedItemPosition()];
                if(redmi610 && "system".equals(driver) && renderer.getSelectedItemPosition()==0){
                    status.setText("Neste Redmi, o Vulkan do sistema é incompatível com o DXVK 3.1.1. Selecione Turnip Gen8 V36.");
                    return;
                }
                getPreferences(0).edit().putString(redmi610?"driver_v2":"driver",driver).apply();
                startActivity(new Intent(this,ProbeActivity.class).putExtra("game",exe.getCanonicalPath()).putExtra("driver",driver).putExtra("backend",renderer.getSelectedItemPosition()==1?"legacy":"modern"));
            }catch(Exception e){status.setText("Falha: "+e.getMessage());}
        });
        Button logs=new Button(this);logs.setText("Exportar último diagnóstico");panel.addView(logs);
        logs.setOnClickListener(v->{
            if(!new File(getFilesDir(),"cars-startup.txt").isFile()){status.setText("Nenhum diagnóstico salvo.");return;}
            Intent i=new Intent(Intent.ACTION_CREATE_DOCUMENT);i.setType("text/plain");i.addCategory(Intent.CATEGORY_OPENABLE);i.putExtra(Intent.EXTRA_TITLE,"cars-startup.txt");startActivityForResult(i,2);
        });
        setContentView(panel);
    }
    protected void onActivityResult(int request,int result,Intent data){
        super.onActivityResult(request,result,data);
        if(request!=2||result!=RESULT_OK||data==null||data.getData()==null)return;
        try(InputStream in=new FileInputStream(new File(getFilesDir(),"cars-startup.txt"));OutputStream out=getContentResolver().openOutputStream(data.getData())){
            if(out==null)throw new IOException("Destino indisponível");byte[] buf=new byte[32768];int n;while((n=in.read(buf))!=-1)out.write(buf,0,n);
            status.setText("Diagnóstico exportado. Envie apenas o TXT.");
        }catch(Exception e){status.setText("Falha: "+e.getMessage());}
    }
}
