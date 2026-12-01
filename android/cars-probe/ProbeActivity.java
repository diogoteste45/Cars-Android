package org.contatg.carsrecomp.carsprobe;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.widget.*;
import java.io.*;

public class ProbeActivity extends Activity {
    static { System.loadLibrary("cars_cars_probe"); }
    private native String runProbe(String path);
    public void onCreate(Bundle b) {
        super.onCreate(b);
        LinearLayout panel=new LinearLayout(this); panel.setOrientation(1); panel.setPadding(24,32,24,24);
        TextView title=new TextView(this); title.setText("Cars • diagnóstico ARM64"); title.setTextSize(23); panel.addView(title);
        TextView text=new TextView(this); text.setTextIsSelectable(true);
        ScrollView scroll=new ScrollView(this); scroll.addView(text); panel.addView(scroll,new LinearLayout.LayoutParams(-1,0,1));
        Button share=new Button(this); share.setText("Compartilhar diagnóstico"); share.setEnabled(false); panel.addView(share); setContentView(panel);
        share.setOnClickListener(v -> {
            Intent i=new Intent(Intent.ACTION_SEND); i.setType("text/plain"); i.putExtra(Intent.EXTRA_TEXT,text.getText().toString());
            startActivity(Intent.createChooser(i,"Diagnóstico CarsRecomp"));
        });
        text.setText("Executando o início do Cars em ARM64…\n\nEsta execução pode parar em uma instrução ainda não implementada. Aguarde o relatório.");
        new Thread(() -> {
            String result;
            try {result=runProbe(new File(getFilesDir(),"Cars.exe").getAbsolutePath());}
            catch(Throwable e) {result="Falha ao executar sonda: "+e;}
            final String report="Cars Android — teste de inicialização\n"+android.os.Build.MODEL+" / Android "+android.os.Build.VERSION.RELEASE+"\n\n"+result;
            try(FileOutputStream out=openFileOutput("cars-startup.txt",MODE_PRIVATE)) {out.write(report.getBytes("UTF-8"));} catch(IOException ignored) {}
            runOnUiThread(() -> {text.setText(report);share.setEnabled(true);});
        },"cars-runtime").start();
    }
}
