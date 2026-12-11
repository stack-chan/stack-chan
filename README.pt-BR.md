# Stack-chan — Firmware em português (voz, cara de gato e menu pt-BR)

Este repositório é um clone do [stack-chan](https://github.com/stack-chan/stack-chan) com as seguintes
customizações para uso em **português do Brasil**:

- **Interação por voz em português** (transcrição, modelo de linguagem e síntese de voz em pt-BR).
- **Cara de gato** como rosto padrão.
- **Menu e interface do usuário em português**.

As alterações são feitas em cima do firmware oficial (arquitetura Moddable JS + MODs), sem reescrever o
projeto. A personalização é composta por:

| Componente | O que foi feito |
| --- | --- |
| MOD de voz | `firmware/mods/examples/ptbr_cat_voice/` — conversa por voz em português (modo Cascata e Live WebRTC). |
| Rosto de gato | `CatFace` (orelhas, olhos, nariz e bigodes) em `firmware/host/modules/ui/components/face/`. |
| Idioma pt-BR | Novo catálogo `firmware/host/app/strings/pt-BR.json` e suporte a `pt-BR` no sistema de localização. |
| Fonte Latin | Fonte `StackchanLatin-12` (Noto Sans) para acentos e caracteres do português. |
| Padrões | `ui.type = "cat"` e `ui.language = "pt-BR"` definidos no `manifest.json` do aplicativo. |

## Pré-requisitos

- Computador com **Windows**, **macOS** ou **Linux** (testado principalmente em Linux; no Windows use o
  PowerShell ou um Visual Studio Developer Shell quando indicado).
- [Node.js](https://nodejs.org/) (v22 ou mais recente recomendado).
- [git](https://git-scm.com/).
- Python 3.12 (usado pelo ESP-IDF/Moddable SDK).
- Um **M5StackChan** (CoreS3 é o alvo padrão; M5Stack, Core2 e CoreS3 também são suportados).
- Cabo USB-C com dados.

## 1. Instalar dependências e configurar o ambiente

A partir da pasta `firmware/`:

```console
npm i
npm run setup
npm run setup -- --device=esp32
npm run doctor
```

Esses comandos instalam o **Moddable SDK** e o **ESP-IDF** via `xs-dev`.

> No Windows, o comando `npm run setup:xsl` (necessário apenas para rebuild do linker em builds de
> depuração) deve ser executado em um **Visual Studio Developer Shell** com `nmake`.
> O uso de Docker não é recomendado no Windows/WSL, pois há problemas conhecidos de conexão com o
> dispositivo a partir do contêiner.

Confira se o `npm run doctor` exibe a versão do Moddable SDK e o dispositivo `esp32` como alvo suportado.

## 2. Gravar o firmware do host

Com o M5StackChan conectado via USB:

```console
npm run flash
```

O alvo padrão é o **M5StackChan CoreS3**. Para outros hardwares:

- Stack-chan RT: `npm run flash:stackchan_rt`
- Takao Core2 + SG90: `npm run flash:takao_core2_sg90`

> [!IMPORTANT]
> Gravar este firmware substitui o firmware de fábrica da M5Stack. Para restaurar, siga o procedimento
> de restauração na [documentação da M5Stack](https://docs.m5stack.com/en/StackChan) usando o M5Burner.

## 3. Configurar a chave da API da OpenAI

A chave é lida a partir da preferência existente **`ai.token`** do host — **não** é embutida no código.

Use a ferramenta de navegador [Preferences](https://stack-chan.github.io/stack-chan/web/preference/) para
gravar a preferência `ai.token` no dispositivo via BLE. Opcionalmente, defina também:

- `ai.context` — texto extra anexado às instruções do assistente (por exemplo, nome e personalidade).

O modo Cascata usa `ai.model` e `ai.voice` quando definidos; o padrão deste MOD é o modelo
`gpt-4o-mini` e a voz `nova`, com o idioma `pt` no Whisper.

## 4. Instalar o MOD de voz em português

A partir de `firmware/`:

```console
npm run mod:build -- mods/examples/ptbr_cat_voice/manifest.json
npm run mod -- mods/examples/ptbr_cat_voice/manifest.json
```

O primeiro comando gera o pacote XSA. O segundo envia o MOD para o dispositivo que já tem o firmware do
host instalado (usa `esptool` e descobre a partição `xs` automaticamente).

## 5. Usar

O MOD adiciona um item **“Conversa com IA”** na gaveta (menu), com três modos:

| Modo | Como usar |
| --- | --- |
| **Desligada** | Encerra a conversa e libera microfone e alto-falante. |
| **Cascata** | Segure o botão A (ou o botão na tela) enquanto fala. Ao soltar, o Whisper transcreve em português, o modelo responde e a fala é sintetizada. |
| **Live WebRTC** | Ative **Conversa OpenAI** na gaveta e fale normalmente após conectar. Há mudo do microfone e, em hosts compatíveis, ativação por palavra-chave. |

O modo **Live WebRTC** exige um host compilado com o provedor WebRTC nativo (padrão nos builds do
CoreS3/M5StackChan CoreS3). Para trocar a chave do Live ou ativar as reações de decisão, copie
`manifest.local.example.json` para `manifest.local.json` dentro da pasta do MOD e compile esse manifesto.
**Nunca** publique uma chave dentro de um arquivo XSA distribuído.

O rosto de **gato** e o idioma **português** já vêm como padrão do aplicativo; você também pode trocá-los
na gaveta (Rosto e Idioma).

## Desenvolvimento

- Guia do firmware (oficial, em inglês): [`firmware/README.md`](firmware/README.md).
- Guia do MOD: [`firmware/mods/README.md`](firmware/mods/README.md).
- Documentação de localização: [`firmware/docs/mod/localization.md`](firmware/docs/mod/localization.md).

Para validar as alterações sem hardware:

```console
cd firmware
npm i
npx tsc --project tsconfig.test.json
node --test --test-concurrency=1 "dist-tests/host/**/*.test.js"
npx tsc --project tsconfig.architecture.json
node --test "dist-architecture/host/**/*.architecture.js"
```

## Limitações conhecidas deste clone

- A **compilação e gravação em hardware não foram executadas** neste ambiente (Moddable SDK/ESP-IDF não
  estão instalados). Os testes unitários do host e os testes de arquitetura foram executados com sucesso;
  a validação final no dispositivo deve ser feita seguindo os passos 1–4 acima.
- A fonte CJK (`StackchanCJK-Regular.ttf`) foi regenerada para incluir os novos textos localizados em
  japonês e chinês; a fonte Latin (`StackchanLatin-Regular.ttf`) é um subconjunto do Noto Sans.

## Licença

Os recursos deste repositório seguem a [Apache License 2.0](LICENSE). A fonte Noto Sans usa a
[SIL Open Font License 1.1](firmware/host/modules/ui/assets/fonts/StackchanLatin-OFL.txt).
