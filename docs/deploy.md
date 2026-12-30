# Colocar no ar

Primeira instalação. Faça a parte A (infra) antes da B (placa). O servidor roda no desktop do homelab: a
preparação dele e a virada estão em [homelab.md](homelab.md). Para reabrir este arquivo:

```sh
nvim ~/Code/googly-fan/docs/deploy.md
```

## Antes de tudo: rede elétrica

Tire o ventilador da tomada antes de mexer. Passe pela lista "Segurança na rede elétrica":

```sh
nvim ~/Code/googly-fan/.claude/skills/novo-dispositivo-esp-homelab/SKILL.md
```

USB **do computador** na placa só com o ventilador fora da tomada e o carregador desconectado da placa.

### Alimentação da placa

Use um **carregador de celular 5 V, 1 A ou mais, inteiro** (sem abrir a carcaça):

- ligado na rede **depois do fusível e antes dos relés**, para a placa ficar sempre energizada;
- com a saída indo no **USB** da placa;
- com os pinos num conector ou tomada isolados, dentro da caixa, sem nada exposto.

**Nunca ligue fio da rede em pino da placa.** O `D5` só vai ao `G`, pela chave: ele não mede tensão.

## A. Infra

### 1. Segredos (Bitwarden Secrets Manager, no site)

1. Crie o projeto `googly-fan`. O plano grátis tem limite de 3 projetos: se não couber, use um que já exista.
2. Crie os segredos `MQTT_PASSWORD_SERVER` e `MQTT_PASSWORD_FAN`, gerados no próprio Bitwarden, só letras e números, até 64.
3. Dê **leitura** nesse projeto à conta de máquina do host. No desktop é a mesma da ponte; em outro host, crie uma e gere o token.
4. Guarde também no gerenciador uma **senha OTA** (8 a 32 caracteres). Você vai digitá-la no portal da placa.

### 2. Subir

No desktop, pelo [homelab.md](homelab.md): o `deploy/.env` diz o projeto e os perfis, e sobe com um comando:

```sh
ssh -t samuel@windowsmuel-1 'cd ~/code/googly-fan/deploy && ./up.sh'
```

Portas: web 8790 (só no próprio desktop), MQTT 1883 (só a rede de casa, com senha). Não redirecione
nenhuma no roteador.

### 3. HTTPS no celular (só tailnet)

O perfil `tailnet` dá ao painel o endereço `https://fan.<tailnet>.ts.net`, sem porta. Abra no celular e use
"Instalar app". Nunca use `funnel`.

### 4. Testar sem a placa (opcional)

Em qualquer máquina, com a pilha de desenvolvimento de pé (`deploy/up.sh`):

```sh
cd ~/Code/googly-fan && git submodule update --init
```

```sh
cd ~/Code/googly-fan/server
```

```sh
npm ci
```

```fish
read -sx BWS_ACCESS_TOKEN
```

```sh
bws run -- 'npm run sim'
```

A tela deve mostrar "Ao vivo". Enter aperta o botão; Ctrl+C desliga a placa simulada.
**Pare a simulada antes de ligar a placa real**: as duas usam o mesmo id.

## B. Placa

### 1. Primeira gravação, por USB (ventilador fora da tomada)

```sh
cd ~/Code/googly-fan
```

Baixa a biblioteca do Electrowright, no commit certo:

```sh
git submodule update --init
```

```sh
pio run -t upload
```

```sh
pio device monitor
```

A serial mostra `boot: servidor ...`, depois `wifi: conectado, IP ...` e `mqtt: conectado`.
Sem servidor configurado, aparece `portal: aberto`.

### 2. Portal

1. No celular, conecte na rede Wi-Fi `googly-fan`. Se a página não abrir sozinha: `http://192.168.4.1`.
2. Toque em "Configure WiFi" e preencha: sua rede (2,4 GHz) e a senha dela; servidor = `<nome do desktop>.local`;
   porta `1883`; usuário `fan`; senha MQTT = `MQTT_PASSWORD_FAN`; a senha OTA.
3. Salve. A placa reinicia e a tela deve mostrar "Ao vivo".

Errou algo? Segure o botão 5 s: o LED da placa pisca enquanto o portal está aberto. Com o Wi-Fi
conectado, ele também abre em `http://<IP da placa>/`. Daí em diante a rede `googly-fan` pede a senha OTA.
O portal fecha sozinho em 5 minutos.

### Mudar o servidor depois, pela rede de casa

Abra `http://<IP da placa>/` (o IP sai na serial) ou `http://fan.local/`. Usuário `admin`, senha = a
**senha OTA**. Dá para trocar endereço, porta, usuário e senha MQTT; o Wi-Fi não muda, o ventilador
não para e a placa reconecta sozinha. Sem senha OTA salva, a página fica desligada.

### 3. Conferir antes de ligar na rede

Ainda por USB, com a rede elétrica desconectada:

- [ ] Toque curto: 1, 2, desligado, com os cliques dos relés. Nunca os dois LEDs acesos.
- [ ] Pela tela do celular: 1, 2 e desligado.
- [ ] Desligue o roteador ou pare o servidor: o botão continua funcionando.
- [ ] Feche a chave: velocidade 1, e a tela acompanha. Abra: desliga.
- [ ] Na velocidade 2, tire e ponha a energia: volta na 2. Desligado, volta desligado.
- [ ] Tire e ponha a energia com a chave fechada: volta como estava, a chave não muda nada.
- [ ] Reinicie 3 vezes seguidas com menos de 60 s cada: na 4ª fica desligado e a serial diz por quê.
- [ ] Segure 5 s: o portal abre.

### 4. Chave liga/desliga (D5)

Chave deslizante de 3 pinos: **pino do meio no `D5`, um dos lados no `G`**, o outro lado solto.
Fios longe da parte de rede.

- Fechar liga na velocidade 1. Abrir desliga.
- Só a mudança de posição manda: depois dela, o app, o MCP e o botão continuam valendo, então a
  chave pode ficar fechada com o ventilador desligado (ou o contrário).
- Ao ligar a energia, volta na última velocidade comandada; a posição da chave não conta.

A chave não abre o portal; isso continua no botão do `D3`.

### 5. Botão acessível (portal)

Com a placa fechada dentro do ventilador, o FLASH fica inalcançável. Se quiser o botão do lado de fora,
ligue um botão de pressão entre `D3` e `GND`, com os fios longe da parte de rede. Não o segure ao
ligar a energia: a placa entra em modo de gravação.

### 6. Atualizar depois, por Wi-Fi

```sh
cd ~/Code/googly-fan
```

```sh
git submodule update --init
```

```fish
read -sx OTA_PASSWORD
```

```sh
pio run -e nodemcuv2_ota -t upload
```

Se `fan.local` não resolver, acrescente `--upload-port <IP da placa>`.

## C. MCP no claude.ai

Só o `/mcp` vai para a internet, e só com o token. O painel continua na rede de casa e na tailnet.

**Antes:** quem tiver o token liga o ventilador de qualquer lugar. Com o módulo de relés suspeito,
só publique depois de trocá-lo: um contato colado não desliga por software, só pelo plugue.

### 1. Token (Bitwarden, no mesmo projeto)

Crie `FAN_MCP_TOKEN`, gerado no Bitwarden, só letras e números, **32 ou mais** caracteres.

### 2. Túnel (Cloudflare Zero Trust)

1. Networks → Tunnels → Create a tunnel → Cloudflared, nome `googly-fan`. É um túnel novo: não reaproveite o da ponte.
2. Copie só o token (o texto longo depois de `--token`) para um segredo `FAN_TUNNEL_TOKEN` no Bitwarden.
   Não rode o comando que a Cloudflare mostra.
3. Em Public Hostname (ou "Published application routes"): `fan.samueldenani.com`, tipo `HTTP`,
   URL `app:8791`. **Nunca `8790`.** Não ponha Cloudflare Access na frente.

### 3. Subir com o túnel

No `deploy/.env` do desktop, `COMPOSE_PROFILES=tailnet,tunnel`, e:

```sh
ssh -t samuel@windowsmuel-1 'cd ~/code/googly-fan/deploy && ./up.sh'
```

### 4. Conferir (esperado: 401 e 404)

```sh
curl -s -o /dev/null -w '%{http_code}\n' -X POST https://fan.samueldenani.com/mcp
```

```sh
curl -s -o /dev/null -w '%{http_code}\n' https://fan.samueldenani.com/
```

### 5. Conector

1. Abra `https://claude.ai/customize/connectors` → "Add custom connector".
2. URL `https://fan.samueldenani.com/mcp`.
3. Entrada "API key", opção "Authorization: Bearer". Cole o `FAN_MCP_TOKEN`.

Não dá para editar depois: para trocar o token, remova o conector e cadastre de novo.
O Claude Code logado na mesma conta usa o mesmo conector.
Abra uma conversa nova: as que já estavam abertas não enxergam as ferramentas. Confira também o nome
do conector, que pode aparecer igual ao de outro do mesmo domínio.

### Desligar o acesso de fora

```sh
docker compose -f ~/code/googly-fan/deploy/compose.yaml --profile tunnel stop tunnel
```

## Se algo falhar

Os comandos abaixo rodam no desktop (`ssh samuel@windowsmuel-1`).

```sh
docker compose -f ~/code/googly-fan/deploy/compose.yaml logs --tail 50
```

- Tela "Placa offline": veja o motivo no log do broker:
  `docker compose -f ~/code/googly-fan/deploy/compose.yaml logs --tail 20 mosquitto`.
  `not authorised` = usuário ou senha errados na placa: usuário `fan`, senha `MQTT_PASSWORD_FAN`
  (não a `SERVER`). Nenhuma linha com `fan` = endereço, porta, Wi-Fi ou firewall.
- Erro 421 no navegador: abra por IP, `.local` ou `.ts.net`, ou suba com `env ALLOWED_HOSTS=<nome> ./up.sh`.
- Parar tudo: `docker compose -f ~/code/googly-fan/deploy/compose.yaml --profile tunnel down`.
