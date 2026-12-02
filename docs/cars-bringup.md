# Cars.exe · Marco 0

Use Linux x64 com Python 3, CMake, GNU time e compilador C++20.

1. Na raiz do repositório, configure e compile a ferramenta.

   ```bash
   git submodule update --init --recursive
   cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
   cmake --build build --target carsrecomp --parallel 2
   ```

2. Rode o inventário com o executável fora do repositório. Se o orçamento padrão
   ficar pequeno, ajuste o seu TOML local e passe o caminho com `--config`.

   ```bash
   bash tools/bringup.sh "/caminho/fora/do/repo/Cars.exe" \
     --out "$HOME/cars-bringup.zip"
   ```

3. Envie somente o ZIP de relatórios. Use outro nome de saída ao repetir a
   medição. O script roda `--emit`, mede tempo e pico de RAM, verifica a compilação
   individual de cada unidade e remove os arquivos de trabalho ao terminar.

O relatório de seções conta chamadas diretas por seção de origem e registra
escritas com endereço absoluto em regiões executáveis. Escritas indiretas são
contadas por origem e têm destino desconhecido. A análise estática não demonstra
que uma escrita foi executada nem confirma autodecriptação.

O Marco 0 usa análise estática por padrão. O log de execução registra essa
decisão. Para um PE compatível e sem traps, a opção `--run` compila o runner e
executa a partir da pasta do PE. Passe `--dxvk-library` com a biblioteca do DXVK
Native e `--dxvk-includes` com seus headers. Esse modo requer SDL2 e um ambiente
gráfico Linux. Por padrão, cada comando tem limite de 300 segundos, ajustável
com `--timeout`.

Mantenha o executável, os fontes gerados e qualquer log local do jogo fora do Git e
do CI. A automação de teste usa somente o triângulo sintético do repositório.

## Termux no Android

Use a pasta pessoal do Termux para o repositório e o build. O PE pode ficar em
Downloads. No Android ARM64, use somente a medição estática do Marco 0.

```bash
pkg install git clang cmake ninja python time
termux-setup-storage
cd ~/CarsRecomp
git fetch origin
git switch cars-marco-0
git submodule update --init --recursive
cmake -S . -B build-termux -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-termux --target carsrecomp --parallel 2
bash tools/bringup.sh "$HOME/storage/downloads/Cars.exe" \
  --carsrecomp "$PWD/build-termux/carsrecomp" --out "$HOME/cars-bringup.zip"
cp -n "$HOME/cars-bringup.zip" "$HOME/storage/downloads/"
```

Os resultados de compilação desse relatório são do ARM64. A execução com DXVK
Native e a validação de compilação em Linux x64 exigem o ambiente alvo.
