package org.contatg.carsrecomp.carsprobe;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.view.Surface;
import android.view.SurfaceView;
import android.view.SurfaceHolder;
import android.widget.*;
import java.io.*;
import java.util.ArrayDeque;

public class ProbeActivity extends Activity {
    static { System.loadLibrary("cars_cars_probe"); }
    private native String runProbe(String path,String log,Surface surface,String libraries,String driver,String mode,String diagnostics);
    private String prepareDriver(String mode) throws IOException {
        if("system".equals(mode))return "";
        if(!"gen8".equals(mode)&&!"r5".equals(mode)&&!"panvk".equals(mode))throw new IOException("Driver inválido");
        File directory=new File(getFilesDir(),"drivers/"+mode);
        if(!directory.isDirectory()&&!directory.mkdirs())throw new IOException("Pasta do driver");
        for(String name:"panvk".equals(mode)?new String[]{"libvulkan_panfrost.so"}:new String[]{"libvulkan_freedreno.so","meta.json"}){
            File target=new File(directory,name);
            File temp=new File(directory,name+".tmp");
            try(InputStream in=getAssets().open("drivers/"+mode+"/"+name);FileOutputStream out=new FileOutputStream(temp)){
                byte[] buf=new byte[65536];int n;while((n=in.read(buf))!=-1)out.write(buf,0,n);
            }
            if(!temp.renameTo(target))throw new IOException("Instalação do driver");
        }
        return directory.getAbsolutePath();
    }
    private native boolean prepareRun();
    private native void requestStop(int reason);
    private boolean started=false,finished=false,exportPending=false;
    private android.os.PowerManager power;
    private android.os.PowerManager.OnThermalStatusChangedListener thermalListener;
    private void exportLog(){
        File log=new File(getFilesDir(),"cars-startup.txt");
        if(!log.isFile()){Toast.makeText(this,"Diagnóstico ainda não disponível",Toast.LENGTH_SHORT).show();return;}
        Intent i=new Intent(Intent.ACTION_CREATE_DOCUMENT);i.setType("text/plain");i.addCategory(Intent.CATEGORY_OPENABLE);i.putExtra(Intent.EXTRA_TITLE,"cars-startup.txt");
        startActivityForResult(i,28);
    }
    @Override protected void onStop(){if(started&&!finished)requestStop(21);super.onStop();}
    @Override protected void onDestroy(){
        if(started&&!finished)requestStop(21);
        if(power!=null&&thermalListener!=null)power.removeThermalStatusListener(thermalListener);
        super.onDestroy();
    }
    private static String summarize(File log) throws IOException {
        ArrayDeque<String> errors=new ArrayDeque<>(), files=new ArrayDeque<>(), tail=new ArrayDeque<>();
        long calls=0;
        try(BufferedReader in=new BufferedReader(new InputStreamReader(new FileInputStream(log),"UTF-8"))){
            String line;while((line=in.readLine())!=null){
                if(line.startsWith("[API]"))calls++;
                else if(line.startsWith("[DIALOG]")||line.startsWith("[ERRO]")||line.startsWith("[MEM-FAULT]")||line.startsWith("[STACK]")||line.startsWith("[EXIT]")||line.contains("Estado na interrupção")||line.startsWith("[SEH]")||line.startsWith("[FALTA]")){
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
            try(FileInputStream in=new FileInputStream(new File(getFilesDir(),"cars-startup.txt"));OutputStream out=getContentResolver().openOutputStream(uri)){
                if(out==null)throw new IOException("Destino indisponível");
                long remaining=in.getChannel().size();byte[] buf=new byte[32768];
                while(remaining>0){int n=in.read(buf,0,(int)Math.min(remaining,buf.length));if(n<0)break;out.write(buf,0,n);remaining-=n;}
                runOnUiThread(()->Toast.makeText(this,"Diagnóstico exportado",Toast.LENGTH_SHORT).show());
            }catch(Exception e){runOnUiThread(()->Toast.makeText(this,"Falha: "+e.getMessage(),Toast.LENGTH_LONG).show());}
        },"cars-log-export").start();
    }
    public void onCreate(Bundle b) {
        super.onCreate(b);
        if(!prepareRun()){Toast.makeText(this,"Execução anterior ainda está encerrando",Toast.LENGTH_LONG).show();finish();return;}
        getWindow().setFlags(android.view.WindowManager.LayoutParams.FLAG_FULLSCREEN,android.view.WindowManager.LayoutParams.FLAG_FULLSCREEN);
        LinearLayout panel=new LinearLayout(this); panel.setOrientation(1); panel.setPadding(24,32,24,24);
        TextView title=new TextView(this); title.setText("Cars v0.31 • DXVK Vulkan ARM64"); title.setTextSize(23); panel.addView(title);
        SurfaceView surface=new SurfaceView(this);
        panel.addView(surface,new LinearLayout.LayoutParams(-1,0,3));
        TextView text=new TextView(this); text.setTextIsSelectable(true);
        ScrollView scroll=new ScrollView(this); scroll.addView(text); panel.addView(scroll,new LinearLayout.LayoutParams(-1,0,1));
        Button share=new Button(this); share.setText("Parar e exportar diagnóstico"); share.setEnabled(true); panel.addView(share); setContentView(panel);
        share.setOnClickListener(v -> {
            if(finished){exportLog();return;}
            exportPending=true;requestStop(22);share.setEnabled(false);
            text.setText("Encerrando o runtime para exportar o diagnóstico sem perder a superfície Vulkan.");
        });
        power=(android.os.PowerManager)getSystemService(POWER_SERVICE);
        thermalListener=status->{
            if(status>=android.os.PowerManager.THERMAL_STATUS_SEVERE&&!finished){
                requestStop(23);
                text.setText("Proteção térmica: encerrando execução.");
            }
        };
        if(power!=null){
            power.addThermalStatusListener(getMainExecutor(),thermalListener);
            if(power.getCurrentThermalStatus()>=android.os.PowerManager.THERMAL_STATUS_SEVERE)requestStop(23);
        }
        text.setText("Executando o início do Cars em ARM64…\n\nLimite de renderização: até 20 FPS. Proteção térmica ativa.");
        surface.getHolder().addCallback(new SurfaceHolder.Callback(){
            public void surfaceCreated(SurfaceHolder holder){
                if(started)return;
                started=true;
                final Surface target=holder.getSurface();
                new Thread(() -> {
            String result;
            try {
                File log=new File(getFilesDir(),"cars-startup.txt");
                try(FileOutputStream out=new FileOutputStream(log)){out.write(("Cars Android v0.31 | "+new java.util.Date()+" | "+android.os.Build.MODEL+" | Android "+android.os.Build.VERSION.RELEASE+"\n").getBytes("UTF-8"));}
                String mode=getIntent().getStringExtra("driver");if(mode==null)mode="system";
                File diagnostics=new File(getFilesDir(),"vulkan-run");
                if(!diagnostics.isDirectory()&&!diagnostics.mkdirs())throw new IOException("Pasta de diagnóstico");
                for(String file:new String[]{"vulkan.jsonl","cars_d3d9.log","terminate.log"})new File(diagnostics,file).delete();
                result=runProbe(getIntent().getStringExtra("game"),log.getAbsolutePath(),target,getApplicationInfo().nativeLibraryDir,prepareDriver(mode),mode,diagnostics.getAbsolutePath());
                result+="\n"+summarize(log);
            }
            catch(Throwable e) {result="Falha ao executar sonda: "+e;}
            final String report="Cars Android — teste de inicialização\n"+android.os.Build.MODEL+" / Android "+android.os.Build.VERSION.RELEASE+"\n\n"+result;

            runOnUiThread(() -> {
                finished=true;
                if(isFinishing()||isDestroyed())return;
                text.setText(report);share.setText("Exportar diagnóstico");share.setEnabled(true);
                if(exportPending){exportPending=false;exportLog();}
            });
        },"cars-runtime").start();
            }
            public void surfaceChanged(SurfaceHolder h,int f,int w,int height){}
            public void surfaceDestroyed(SurfaceHolder h){if(started&&!finished)requestStop(21);}
        });
    }
}
