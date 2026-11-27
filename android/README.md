# APK de teste do DFDRecomp

O workflow Android gera o PE32 de demonstração, recompila para C++ e empacota o
binário ARM64 e o DXVK Native no APK. O aplicativo executa somente a fixture
embutida e verifica as cores do triângulo e do fundo. Consulte `adb logcat -s DFDRecomp`
para detalhes da execução no aparelho. A biblioteca usa o driver Vulkan do sistema.

O patch WSI é do [RunnerRecompiled](https://github.com/singlemate/RunnerRecompiled/blob/main/pc/dxvk/README.md),
de singlemate, e é distribuído sob a licença zlib do DXVK. O build empacota a
licença do DXVK junto com o APK. O teste é assinado com chave de depuração.
