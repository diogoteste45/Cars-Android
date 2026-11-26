# Runtime gráfico D3D9

O módulo `dfd_dxvk_d3d9` carrega a biblioteca compartilhada do DXVK Native, chama `Direct3DCreate9` e mantém a biblioteca carregada enquanto o objeto D3D9 está vivo. Compile usando os headers nativos da mesma versão da biblioteca.

No Linux, configure e rode o diagnóstico:

```sh
cmake -S runtime -B build-runtime \
  -DDFD_DXVK_NATIVE_INCLUDE_DIRS="/caminho/dxvk/include/native/windows;/caminho/dxvk/include/native/directx"
cmake --build build-runtime
./build-runtime/dfd_dxvk_probe /caminho/libdxvk_d3d9.so
```

Use o nome da biblioteca produzida pelo seu build. O diagnóstico lista os adaptadores anunciados pelo backend. Falhas de carga, símbolo ausente, retorno nulo e ausência de adaptadores retornam código diferente de zero.

No Android, o mesmo projeto CMake pode ser configurado com o toolchain do NDK e `ANDROID_ABI=arm64-v8a`. O alvo estático foi preparado para ligação a uma biblioteca do aplicativo e requer um DXVK Native compilado para Android. Os headers, a biblioteca DXVK e o driver Vulkan são externos ao DFDRecomp.

A API deste módulo é do host. A integração do convidado x86 precisa manter handles e vtables de 32 bits em memória convidada e encaminhar as chamadas para os objetos COM nativos. Criação de dispositivo, superfícies e apresentação fazem parte dessa integração. A validação diferencial com Unicorn continua necessária antes de validar a execução de um jogo recompilado.

Referências: [DXVK](https://github.com/doitsujin/dxvk#dxvk-native) e [RunnerRecompiled](https://github.com/singlemate/RunnerRecompiled).
