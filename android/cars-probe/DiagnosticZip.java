package org.contatg.carsrecomp.carsprobe;
import java.io.*;
import java.util.zip.*;

final class DiagnosticZip {
    private DiagnosticZip(){}
    static void write(File root,OutputStream target) throws IOException {
        if(target==null)throw new IOException("Destino indisponível");
        try(ZipOutputStream zip=new ZipOutputStream(target)){
            for(String name:new String[]{"cars-startup.txt","vulkan-run/native-crash.txt","vulkan-run/missing-blocks.tsv","vulkan-run/missing-items.log","vulkan-run/vulkan.jsonl","vulkan-run/terminate.log"}){
                File f=new File(root,name);
                if(!f.isFile())continue;
                zip.putNextEntry(new ZipEntry(name));
                try(FileInputStream in=new FileInputStream(f)){
                    byte[] buffer=new byte[32768];long remaining=in.getChannel().size();
                    while(remaining>0){int n=in.read(buffer,0,(int)Math.min(remaining,buffer.length));if(n<0)break;zip.write(buffer,0,n);remaining-=n;}
                }
                zip.closeEntry();
            }
        }
    }
    static String exits(android.content.Context context){
        StringBuilder out=new StringBuilder();
        try{
            android.app.ActivityManager am=context.getSystemService(android.app.ActivityManager.class);
            if(am!=null)for(android.app.ApplicationExitInfo e:am.getHistoricalProcessExitReasons(context.getPackageName(),0,8)){
                out.append("[ANDROID-EXIT] time=").append(e.getTimestamp()).append(" reason=").append(e.getReason())
                   .append(" status=").append(e.getStatus()).append(" importance=").append(e.getImportance()).append(" description=").append(e.getDescription()).append('\n');
            }
        }catch(RuntimeException ex){out.append("[ANDROID-EXIT] unavailable\n");}
        return out.toString();
    }
}
