# DFXVideo — Correção da seleção RGB AR24

## Hardware testado

- Semp Toshiba STI IS 1412
- Placa-mãe R40IIx Rev. 0.2
- Intel Pentium Dual-Core T4300
- Intel GL40 / GMA 4500M
- Driver gráfico: i915
- Mageia 10 x86_64
- X11 DefaultDepth: 24

## Diagnóstico

O `xvinfo` mostrou que o XVideo disponibiliza o formato:

- AR24
- RGB packed
- 32 bpp
- depth 32

O DFXVideo original detectava esse formato, mas comparava:

    Xv RGB depth = 32
    X11 DefaultDepth = 24

Quando os valores eram diferentes, o código descartava o RGB e selecionava o modo YUV de backup.

O próprio `xvinfo` confirmou que o adaptador Xv utiliza visual de depth 24, enquanto o formato AR24 possui depth 32. Portanto, a diferença não significava, neste ambiente, que o formato RGB fosse incompatível com a execução do plugin.

## Correção

Arquivo:

    plugins/dfxvideo/draw.c

Alterações:

1. Corrigido o diagnóstico do ID RGB:

       xv_id -> rgb_id

2. Removido o fallback que descartava o RGB quando:

       xv_depth != depth

A seleção RGB existente permanece:

    else if (rgb_port != -1) {
        xv_port = rgb_port;
        xv_id = rgb_id;
    }

Não foi alterada a criação da imagem Xv nem o restante do fluxo RGB.

## Recompilação

Após a alteração final, foi realizada uma recompilação forçada para garantir que o código-fonte modificado fosse realmente incorporado à biblioteca:

    cd ~/projetos/pcsxr-ferrari/pcsxr-original/plugins/dfxvideo
    touch draw.c
    make -j1

A compilação recompilou `draw.c` e refez o link da biblioteca:

    .libs/libDFXVideo.so

A biblioteca utilizada pelo PCSXR foi verificada através dos links:

    ~/.pcsxr/plugins/libDFXVideo.so
    ~/.psemu-plugins/libDFXVideo.so

Ambos apontam para:

    ~/projetos/pcsxr-ferrari/pcsxr-original/plugins/dfxvideo/.libs/libDFXVideo.so

## Validação em execução

O PCSXR foi executado com a biblioteca recém-recompilada.

Durante a criação do display foi observado repetidamente:

    RGB mode found.  id: 34325241, depth: 32
    Warning: Depth does not match screen depth (24)

A mensagem de fallback:

    Acceptable RGB mode not found. Using YUV.

não apareceu.

Isso confirma que o código não descartou o formato RGB AR24 devido à diferença entre depth 32 e DefaultDepth 24.

## Teste prático final

Jogo utilizado:

    Crash Team Racing
    SCUS-94426

O teste foi realizado depois da recompilação forçada da biblioteca.

Resultado observado:

- PCSXR iniciou normalmente.
- O jogo iniciou normalmente.
- Imagem normal.
- Controle funcionando normalmente.
- Áudio normal.
- Velocidade do jogo normal.
- Jogabilidade normal.

## Evidência do formato utilizado

O ID observado:

    34325241

corresponde ao formato Xv AR24 informado pelo `xvinfo`.

O ambiente possui:

    X11 DefaultDepth = 24
    Xv AR24 depth = 32

Mesmo com essa diferença, o caminho RGB foi selecionado e o jogo funcionou normalmente.

## Conclusão

No ambiente testado, a diferença entre o depth 32 do formato Xv AR24 e o DefaultDepth 24 do X11 não impede o funcionamento do caminho RGB.

O fallback automático para YUV existente no DFXVideo original era desnecessário nesse ambiente e impedia a utilização do formato RGB AR24 disponível.

A correção foi validada tanto em nível de compilação quanto em execução real do PCSXR com um jogo.

## Patch reproduzível

Patch:

    ~/pcsxr-dfxvideo-rgb-ar24.patch

Arquivo-fonte modificado:

    plugins/dfxvideo/draw.c

Para verificar a alteração:

    git diff --no-ext-diff -- plugins/dfxvideo/draw.c

Para recompilar:

    cd ~/projetos/pcsxr-ferrari/pcsxr-original/plugins/dfxvideo
    touch draw.c
    make -j1

## Estado

STATUS: RESOLVIDO E VALIDADO

A correção do caminho RGB AR24 no DFXVideo foi concluída e testada em hardware real.

Não há necessidade de novas alterações neste ponto, salvo se forem encontrados posteriormente problemas relacionados ao Xv/RGB em outro hardware ou configuração gráfica.
