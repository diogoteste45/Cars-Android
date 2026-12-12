package org.contatg.carsrecomp.carsprobe;
import java.io.*;
import java.util.zip.*;
import android.content.ContentResolver;
import android.content.ContentValues;
import android.provider.MediaStore;
import android.net.Uri;

final class DiagnosticZip {
    private DiagnosticZip(){}
    private static final String[] FILES=new String[]{"cars-startup.txt","vulkan-run/native-crash.txt","vulkan-run/missing-blocks.tsv","vulkan-run/missing-items.log","vulkan-run/vulkan.jsonl","vulkan-run/terminate.log","vulkan-run/cars_d3d9.log","vulkan-run/d3d9.log","vulkan-run/app_process64_d3d9.log"};
    static long bytes(File root){
        long n=0;
        for(String name:FILES)n+=new File(root,name).length();
        return n;
    }
    static String saveLive(android.content.Context context,String snapshot) throws IOException {
        File root=context.getFilesDir();
        if(!new File(root,FILES[0]).isFile())throw new IOException("Sessão ainda sem log");
        ContentResolver resolver=context.getContentResolver();
        ContentValues values=new ContentValues();
        String name="Cars-"+System.currentTimeMillis()+".zip";
        values.put(MediaStore.MediaColumns.DISPLAY_NAME,name);
        values.put(MediaStore.MediaColumns.MIME_TYPE,"application/zip");
        values.put(MediaStore.MediaColumns.RELATIVE_PATH,android.os.Environment.DIRECTORY_DOWNLOADS);
        values.put(MediaStore.MediaColumns.IS_PENDING,1);
        Uri uri=resolver.insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI,values);
        if(uri==null)throw new IOException("Downloads indisponível");
        try{
            write(root,resolver.openOutputStream(uri,"w"),snapshot);
            values.clear();
            values.put(MediaStore.MediaColumns.IS_PENDING,0);
            if(resolver.update(uri,values,null,null)!=1)throw new IOException("Não foi possível publicar o ZIP");
            return name;
        }catch(IOException|RuntimeException error){
            try{resolver.delete(uri,null,null);}catch(RuntimeException ignored){}
            throw error;
        }
    }
    static void write(File root,OutputStream target) throws IOException {
        write(root,target,null);
    }
    private static void write(File root,OutputStream target,String snapshot) throws IOException {
        if(target==null)throw new IOException("Destino indisponível");
        try(ZipOutputStream zip=new ZipOutputStream(new BufferedOutputStream(target,65536))){
            zip.setLevel(Deflater.BEST_SPEED);
            byte[] buffer=new byte[65536];
            if(snapshot!=null){
                zip.putNextEntry(new ZipEntry("sessao.tsv"));
                zip.write(snapshot.getBytes("UTF-8"));
                zip.closeEntry();
            }
            for(String name:FILES){
                File f=new File(root,name);
                if(!f.isFile())continue;
                zip.putNextEntry(new ZipEntry(name));
                try(FileInputStream in=new FileInputStream(f)){
                    long remaining=in.getChannel().size();
                    while(remaining>0){int n=in.read(buffer,0,(int)Math.min(remaining,buffer.length));if(n<0)throw new EOFException(name);zip.write(buffer,0,n);remaining-=n;}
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
