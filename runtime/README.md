# Runtime gráfico D3D9

O módulo `cars_dxvk_d3d9` carrega a biblioteca compartilhada do DXVK Native, chama `Direct3DCreate9` e mantém a biblioteca carregada enquanto o objeto D3D9 está vivo. Compile usando os headers nativos da mesma versão da biblioteca.

No Linux, configure e rode o diagnóstico:

```sh
cmake -S runtime -B build-runtime \
  -DCARS_DXVK_NATIVE_INCLUDE_DIRS="/caminho/dxvk/include/native/windows;/caminho/dxvk/include/native/directx"
cmake --build build-runtime
./build-runtime/cars_dxvk_probe /caminho/libdxvk_d3d9.so
```

Use o nome da biblioteca produzida pelo seu build. O diagnóstico lista os adaptadores anunciados pelo backend. Falhas de carga, símbolo ausente, retorno nulo e ausência de adaptadores retornam código diferente de zero.

No Android, o mesmo projeto CMake pode ser configurado com o toolchain do NDK e `ANDROID_ABI=arm64-v8a`. O alvo estático foi preparado para ligação a uma biblioteca do aplicativo e requer um DXVK Native compilado para Android. Os headers, a biblioteca DXVK e o driver Vulkan são externos ao CarsRecomp.

A API deste módulo é do host. A integração do convidado x86 precisa manter handles e vtables de 32 bits em memória convidada e encaminhar as chamadas para os objetos COM nativos. Criação de dispositivo, superfícies e apresentação fazem parte dessa integração. A validação diferencial com Unicorn continua necessária antes de validar a execução de um jogo recompilado.

Referências: [DXVK](https://github.com/doitsujin/dxvk#dxvk-native) e [RunnerRecompiled](https://github.com/singlemate/RunnerRecompiled).


## PoC PE32 recompilado

O runner experimental em `guest/` mapeia o PE no endereço original, preenche a IAT e chama o entry point em C++ gerado. O PoC usa `Direct3DCreate9`, `CreateDevice`, `Clear`, `Present` e `Release` através de objetos COM de 32 bits no convidado. A integração de janela usa SDL2.

O workflow `d3d9-poc.yml` usa o pacote Linux x64 do DXVK Native 3.1.1 com headers da mesma revisão, SDL2, Xvfb e Vulkan por software. O teste lê o pixel do back buffer para 120 frames e inclui um controle negativo que executa o mesmo C++ gerado com outro valor esperado.

Para testar localmente, gere o PE32 com `python3 tests/poc/make_pe.py build-poc/cars_d3d9_poc.exe` (crie o diretório primeiro), execute `carsrecomp --emit` e configure `runtime/` com `-DCARS_BUILD_POC_RUN=ON`, `-DCARS_GENERATED_DIR=/caminho/absoluto/gen` e os headers DXVK Native. Execute `cars_poc_run <PE32> <biblioteca DXVK Native>` com `CARS_VERIFY=1 CARS_EXPECT_MUL=2`. O teste sem DXVK, SDL2 nem GPU pode ser executado com `sh tests/poc/run_host_test.sh`.

Execute apenas fixtures PE32 conhecidas. Este runner de teste usa mapeamento fixo, um contexto global de execução e suporte parcial às APIs de janela e D3D9. O runtime Android e a validação diferencial com Unicorn são marcos separados.
