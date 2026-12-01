# APK de teste do CarsRecomp

O workflow Android gera o PE32 de demonstração, recompila para C++ e empacota o
binário ARM64 e o DXVK Native no APK. O aplicativo executa somente a fixture
embutida e verifica as cores do triângulo e do fundo. Consulte `adb logcat -s CarsRecomp`
para detalhes da execução no aparelho. O APK instala ao lado do PoC anterior. O seletor começa em **Turnip Gen8 V36**,
com **Turnip v26.3.0-R5** e **Vulkan do sistema** disponíveis. O carregamento
Turnip usa libadrenotools e os binários de stevenmxz, com SHA-256 fixados no workflow.
Se uma tentativa com Turnip retornar erro, o app tenta o Vulkan do sistema.
A versão 1.3 do Vulkan não garante que o driver exponha todos os recursos do DXVK 3.x.

O patch WSI é do [RunnerRecompiled](https://github.com/singlemate/RunnerRecompiled/blob/main/pc/dxvk/README.md),
de singlemate, e é distribuído sob a licença zlib do DXVK. O build empacota a
licença do DXVK junto com o APK. O teste é assinado com chave de depuração.
