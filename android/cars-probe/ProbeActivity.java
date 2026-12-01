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
    private boolean started=false;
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
    public void onCreate(Bundle b) {
        super.onCreate(b);
        getWindow().setFlags(android.view.WindowManager.LayoutParams.FLAG_FULLSCREEN,android.view.WindowManager.LayoutParams.FLAG_FULLSCREEN);
        LinearLayout panel=new LinearLayout(this); panel.setOrientation(1); panel.setPadding(24,32,24,24);
        TextView title=new TextView(this); title.setText("Cars v0.25 • DXVK Vulkan ARM64"); title.setTextSize(23); panel.addView(title);
        SurfaceView surface=new SurfaceView(this);
        panel.addView(surface,new LinearLayout.LayoutParams(-1,0,3));
        TextView text=new TextView(this); text.setTextIsSelectable(true);
        ScrollView scroll=new ScrollView(this); scroll.addView(text); panel.addView(scroll,new LinearLayout.LayoutParams(-1,0,1));
        Button share=new Button(this); share.setText("Compartilhar diagnóstico"); share.setEnabled(false); panel.addView(share); setContentView(panel);
        share.setOnClickListener(v -> {
            Intent i=new Intent(Intent.ACTION_SEND); i.setType("text/plain"); i.putExtra(Intent.EXTRA_TEXT,text.getText().toString());
            startActivity(Intent.createChooser(i,"Diagnóstico CarsRecomp"));
        });
        text.setText("Executando o início do Cars em ARM64…\n\nEsta execução pode parar em uma instrução ainda não implementada. Aguarde o relatório.");
        surface.getHolder().addCallback(new SurfaceHolder.Callback(){
            public void surfaceCreated(SurfaceHolder holder){
                if(started)return;
                started=true;
                final Surface target=holder.getSurface();
                new Thread(() -> {
            String result;
            try {
                File log=new File(getFilesDir(),"cars-startup.txt");
                try(FileOutputStream out=new FileOutputStream(log)){out.write(("Cars Android v0.25 | "+new java.util.Date()+" | "+android.os.Build.MODEL+" | Android "+android.os.Build.VERSION.RELEASE+"\n").getBytes("UTF-8"));}
                String mode=getIntent().getStringExtra("driver");if(mode==null)mode="system";
                File diagnostics=new File(getFilesDir(),"vulkan-run");
                if(!diagnostics.isDirectory()&&!diagnostics.mkdirs())throw new IOException("Pasta de diagnóstico");
                for(String file:new String[]{"vulkan.jsonl","cars_d3d9.log","terminate.log"})new File(diagnostics,file).delete();
                result=runProbe(getIntent().getStringExtra("game"),log.getAbsolutePath(),target,getApplicationInfo().nativeLibraryDir,prepareDriver(mode),mode,diagnostics.getAbsolutePath());
                result+="\n"+summarize(log);
            }
            catch(Throwable e) {result="Falha ao executar sonda: "+e;}
            final String report="Cars Android — teste de inicialização\n"+android.os.Build.MODEL+" / Android "+android.os.Build.VERSION.RELEASE+"\n\n"+result;

            runOnUiThread(() -> {text.setText(report);share.setEnabled(true);});
        },"cars-runtime").start();
            }
            public void surfaceChanged(SurfaceHolder h,int f,int w,int height){}
            public void surfaceDestroyed(SurfaceHolder h){}
        });
    }
}
