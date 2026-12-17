# Stack-chan — Firmware em português (voz, cara de gato e menu pt-BR)

Este repositório é um fork do [stack-chan](https://github.com/stack-chan/stack-chan) com as seguintes
customizações para uso em **português do Brasil**:

- **Interação por voz em português** com o Google Gemini Live (voz-para-voz em pt-BR, numa conexão só).
- **Cara de gato** como rosto padrão.
- **Menu e interface do usuário em português**.

As alterações são feitas em cima do firmware oficial (arquitetura Moddable JS + MODs), sem reescrever o
projeto. A personalização é composta por:

| Componente | O que foi feito |
| --- | --- |
| MOD de voz | `firmware/mods/examples/ptbr_cat_voice/` — conversa por voz em português com o Google Gemini Live. |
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

## 3. Conectar no Wi-Fi e abrir as configurações

No primeiro uso, ligue o aparelho e siga a tela de configurações (Settings) para conectar na sua rede
Wi-Fi. A conversa por voz precisa de rede, e é também nas configurações que o idioma e o rosto podem
ser trocados depois.

## 4. Configurar a chave da API do Gemini

A chave é lida a partir da preferência existente **`ai.token`** do host — **não** é embutida no código.
Use uma **chave de API do Google AI Studio (Gemini)**, gratuita em <https://aistudio.google.com/apikey>.

Use a ferramenta de navegador [Preferences](https://stack-chan.github.io/stack-chan/web/preference/) para
gravar a preferência `ai.token` no dispositivo via BLE.

O modelo e a voz ficam no `manifest.json` do MOD (`geminiLive.model` e `geminiLive.voice`); o padrão é
o modelo `gemini-4-live` e a voz `aoede`, com instruções de gatinho em
português do Brasil.

## 5. Instalar o MOD de voz em português

A partir de `firmware/`:

```console
npm run mod:build -- mods/examples/ptbr_cat_voice/manifest.json
npm run mod -- mods/examples/ptbr_cat_voice/manifest.json
```

O primeiro comando gera o pacote XSA. O segundo envia o MOD para o dispositivo que já tem o firmware do
host instalado (usa `esptool` e descobre a partição `xs` automaticamente).

## 6. Usar

O MOD adiciona um item **“Conversa com IA”** na gaveta (menu), com dois modos:

| Modo | Como usar |
| --- | --- |
| **Desligada** | Encerra a conversa e libera microfone e alto-falante. |
| **Conversa Gemini** | Ative **Conversa com IA → Conversa Gemini** e depois o botão **Conversa Gemini**. Fale normalmente. Há também **Silenciar microfone**. |

Para trocar a chave sem usar a preferência, copie `manifest.local.example.json` para
`manifest.local.json` dentro da pasta do MOD, edite a chave nele e instale esse manifesto:

```console
npm run mod:build -- mods/examples/ptbr_cat_voice/manifest.local.json
npm run mod -- mods/examples/ptbr_cat_voice/manifest.local.json
```

**Nunca** publique uma chave dentro de um arquivo XSA distribuído.

O rosto de **gato** e o idioma **português** já vêm como padrão do aplicativo; você também pode trocá-los
na gaveta (Rosto e Idioma).

## Atualização OTA (Wi‑Fi, CoreS3)

Nos alvos CoreS3 / M5StackChan CoreS3 o host usa partições `ota_0` / `ota_1`. O primeiro flash
ainda é por USB/WebSerial (bootloader + tabela + `xs_esp32.bin`). Depois, com a preferência
`update.key` definida, o robô escuta em `http://IP:8070/ota?key=…` e aceita o binário do host
(`xs_esp32.bin`). Detalhes: [`docs/operations/firmware-ota.md`](docs/operations/firmware-ota.md).

## Desenvolvimento

- Guia do firmware (oficial, em inglês): [`firmware/README.md`](firmware/README.md).
- Guia do MOD: [`firmware/mods/README.md`](firmware/mods/README.md).
- Documentação de localização: [`firmware/docs/mod/localization.md`](firmware/docs/mod/localization.md).
- OTA Wi‑Fi: [`docs/operations/firmware-ota.md`](docs/operations/firmware-ota.md).

Para validar as alterações sem hardware:

```console
cd firmware
npm i
npx tsc --project tsconfig.test.json
node --test --test-concurrency=1 "dist-tests/host/**/*.test.js"
npx tsc --project tsconfig.architecture.json
node --test "dist-architecture/host/**/*.architecture.js"
```

## Limitações conhecidas deste fork

- A **compilação e gravação em hardware não foram executadas** neste ambiente (Moddable SDK/ESP-IDF não
  estão instalados). Os testes unitários do host e os testes de arquitetura foram executados com sucesso;
  a validação final no dispositivo deve ser feita seguindo os passos 1–6 acima.
- A fonte CJK (`StackchanCJK-Regular.ttf`) foi regenerada para incluir os novos textos localizados em
  japonês e chinês; a fonte Latin (`StackchanLatin-Regular.ttf`) é um subconjunto do Noto Sans.

## Licença

Os recursos deste repositório seguem a [Apache License 2.0](LICENSE). A fonte Noto Sans usa a
[SIL Open Font License 1.1](firmware/host/modules/ui/assets/fonts/StackchanLatin-OFL.txt).
