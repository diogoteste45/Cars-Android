package org.contatg.dfdrecomp.carsprobe;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.widget.*;
import java.io.*;
import java.security.MessageDigest;

public class MainActivity extends Activity {
    private TextView status;
    private Button choose;
    public void onCreate(Bundle b) {
        super.onCreate(b);
        LinearLayout panel = new LinearLayout(this);
        panel.setOrientation(1); panel.setPadding(32,48,32,32);
        TextView title = new TextView(this); title.setText("DFDRecomp • Cars"); title.setTextSize(26);
        panel.addView(title);
        status = new TextView(this);
        status.setText("Teste de inicialização ARM64\n\nEste APK executa o código recompilado do Cars até a próxima função ou instrução ainda não implementada. Não é uma versão jogável.\n\nO renderizador desta sonda não abre a janela do jogo. O suporte x87 ARM64 ainda não foi implementado.\n\nSelecione o mesmo Cars.exe usado no projeto. O executável não é incluído no APK.");
        panel.addView(status);
        choose = new Button(this); choose.setText("Selecionar Cars.exe");
        choose.setOnClickListener(v -> {
            Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
            i.setType("*/*"); i.addCategory(Intent.CATEGORY_OPENABLE);
            startActivityForResult(i, 1);
        });
        panel.addView(choose); setContentView(panel);
    }
    protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request,result,data);
        if(request!=1 || result!=RESULT_OK || data==null || data.getData()==null) return;
        Uri uri=data.getData(); choose.setEnabled(false); status.setText("Conferindo executável…");
        new Thread(() -> {
            File pending=new File(getFilesDir(),"Cars.pending");
            try {
                MessageDigest digest=MessageDigest.getInstance("SHA-256");
                try(InputStream in=getContentResolver().openInputStream(uri); OutputStream out=new FileOutputStream(pending)) {
                    if(in==null) throw new IOException("Não foi possível abrir o arquivo");
                    byte[] buf=new byte[65536]; long total=0; int n;
                    while((n=in.read(buf))!=-1) {
                        total+=n; if(total>17893376L) throw new IOException("Executável diferente do esperado");
                        digest.update(buf,0,n); out.write(buf,0,n);
                    }
                    if(total!=17893376L) throw new IOException("Tamanho do executável não confere");
                }
                StringBuilder hash=new StringBuilder();
                for(byte item:digest.digest()) hash.append(String.format("%02x",item&255));
                if(!hash.toString().equals(BuildInput.SHA256)) throw new IOException("SHA-256 diferente: este APK foi recompilado para outro executável");
                File game=new File(getFilesDir(),"Cars.exe");
                if(!pending.renameTo(game)) throw new IOException("Não foi possível preparar o executável");
                runOnUiThread(() -> { choose.setEnabled(true); status.setText("Executável conferido. Abrindo sonda…"); startActivity(new Intent(this,ProbeActivity.class)); });
            } catch(Exception e) {
                pending.delete(); runOnUiThread(() -> {choose.setEnabled(true); status.setText("Falha: "+e.getMessage());});
            }
        },"cars-input").start();
    }
}
