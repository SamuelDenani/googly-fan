# O ventilador na bancada do Electrowright

A bancada do [Electrowright](https://github.com/SamuelDenani/electrowright) mostra, na réplica da placa, o que o ventilador
lê e comanda. **Ela só olha:** o usuário dela no broker não tem como mudar a velocidade. Para reabrir:

```sh
nvim ~/Code/googly-fan/docs/electrowright.md
```

```
placa → broker (ew/fan/...) → servidor do Electrowright → bancada
```

**Estado em 30/12:** só o código. Nada foi gravado na placa nem posto no desktop, e o ventilador funciona igual sem isto.

## Simular, sem placa e sem broker

Já funciona: a bancada roda a lógica do ventilador, a mesma da placa. Suba o servidor do Electrowright assim, na pasta dele, e
escolha o firmware `fan` no modo Simulado:

```sh
env ELECTROWRIGHT_FIRMWARE_DIR=$HOME/Code/googly-fan/server/sim npm start
```

Ela precisa da ligação de verdade desenhada: `D1` no `IN1` e `D2` no `IN2` do módulo de relés, com `VCC` e `GND`, e o botão do
`D3` ao `G`. Nada disso alcança o ventilador.

## Ver ao vivo

Nesta ordem. Cada passo pode ficar para outro dia: sem o seguinte, nada quebra.

1. **Bitwarden, no site:** no projeto `googly-fan`, crie o segredo `MQTT_PASSWORD_ELECTROWRIGHT`, gerado lá mesmo, só letras e
   números, até 64. Volta atrás: apague o segredo e repita o passo 2.
2. **Terminal do desktop, na WSL.** Pede a senha do `sudo`. A placa reconecta em até uns 80 s e o ventilador não para:

   ```sh
   cd ~/code/googly-fan && git pull --ff-only && ./deploy/up.sh
   ```

   Volta atrás: o passo 1.
3. **Gravar a placa, no terminal do Mac (fish).** Do desktop não dá: a placa precisa abrir uma conexão de volta, e a WSL não a
   recebe. **O ventilador para durante a gravação** e volta sozinho na última velocidade. Deve terminar com `SUCCESS`:

   ```fish
   cd ~/Code/googly-fan && git pull --ff-only && git submodule update --init
   set -x BWS_ACCESS_TOKEN (security find-generic-password -s googly-fan-bws -a $USER -w)
   bws run -- 'OTA_PASSWORD="$FAN_OTA_PASSWORD" pio run -e nodemcuv2_ota -t upload'
   ```

   Confira o botão, a chave e o painel. Volta atrás, no mesmo terminal (a velocidade salva continua):

   ```fish
   git checkout 997df45
   bws run -- 'OTA_PASSWORD="$FAN_OTA_PASSWORD" pio run -e nodemcuv2_ota -t upload'
   git checkout main
   ```

   Se a placa não voltar para a rede, só pelo USB, com o ventilador fora da tomada ([deploy.md](deploy.md), B1).
4. **A bancada,** no mesmo terminal, na pasta do Electrowright já atualizado e com o servidor dela parado. `<NOME>` é o nome
   do Windows:

   ```fish
   git pull --ff-only && npm ci
   bws run -- 'ELECTROWRIGHT_MQTT_URL=mqtt://<NOME>.local:1883 ELECTROWRIGHT_MQTT_USERNAME=electrowright ELECTROWRIGHT_MQTT_PASSWORD="$MQTT_PASSWORD_ELECTROWRIGHT" npm start'
   ```

   Na bancada, selecione a placa e escolha o aparelho `fan`, ou peça ao Claude. Volta atrás: pare e suba só com `npm start`.

## O que aparece

- **`D1` e `D2`** são os relés, e o módulo liga em nível baixo: `0` é ligado. É o que a placa mandou, não o que o motor fez.
- **`D3`** é o botão e **`D5`** a chave: `0` é apertado ou fechado.
- Com o broker fora, a placa guarda os últimos 64 eventos e conta tudo quando ele volta.

## O que falta medir

A meta é o relé aparecer na bancada em até 300 ms na rede de casa. Em 30/12, numa máquina só, sem Wi-Fi e com a placa
simulada, deu até 1 ms no broker de verdade (o `npm run e2e` mede e escreve no log) e até 3 ms com o código da bancada.

Falta o número de casa. Meça depois do passo 3 e antes do 4, que prende o terminal. **O comando abaixo mexe no
ventilador:** liga na velocidade 1 e desliga cinco vezes, uns 20 s, e devolve a velocidade em que estava. No mesmo
terminal do Mac:

```fish
cd ~/Code/googly-fan/server && npm ci
bws run -- 'MQTT_URL=mqtt://<NOME>.local:1883 npm run mirror:delay'
```

O tempo conta do comando até o relé solto chegar pelo espelho, então inclui a ida até a placa e é maior que o do espelho
sozinho: se ficar abaixo de 300 ms, a meta está cumprida. Anote a mediana e o pior aqui e na issue #11 do Electrowright.
