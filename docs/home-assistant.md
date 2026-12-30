# O ventilador no Home Assistant

O ventilador aparece como um aparelho só, "Ventilador": desligado, velocidade 1 (50%) e velocidade 2 (100%). Para
reabrir:

```sh
nvim ~/Code/googly-fan/docs/home-assistant.md
```

```
Home Assistant (container) → rede googly-fan_home-assistant, sem saída → broker → placa
```

O servidor anuncia o ventilador pelo próprio broker ([MQTT discovery](https://www.home-assistant.io/integrations/mqtt/#mqtt-discovery)),
e o Home Assistant fala direto com a placa, nos tópicos de [mqtt-contract.md](mqtt-contract.md). O firmware não muda.

**Estado em 30/12:** ligado. O Home Assistant do desktop lista o ventilador, com a velocidade que a placa informa. Falta ver
um comando saindo dele: o ensaio com comandos foi com a placa simulada.

## Ligar

Para refazer, por exemplo em outro desktop. A placa já precisa estar nele ([homelab.md](homelab.md), "Preparar outro
desktop"). Sem estes passos, nada muda.

1. **Bitwarden, no site:** no projeto `googly-fan`, crie o segredo `MQTT_PASSWORD_HOME_ASSISTANT`, gerado lá mesmo, só
   letras e números, até 64. Volta atrás: apague o segredo e repita o passo 2.
2. **Terminal do desktop, na WSL.** Pede a senha do `sudo`. A placa reconecta em até uns 80 s e o ventilador não para:

   ```sh
   cd ~/code/googly-fan && git pull --ff-only && ./deploy/up.sh
   ```

   Deve terminar com `ok: Home Assistant can reach the broker at fan-broker, port 1883, user home-assistant` (com o
   perfil `tailnet`, vem mais a linha dele). Se recusar com `another copy already answers`, o túnel ainda está no Mac:
   termine a mudança antes.
3. **Tela do Home Assistant:** **Configurações > Dispositivos e serviços > Adicionar integração**. Procure `MQTT`, toque
   nele e, na lista que abre, no `MQTT` que tem um **+**. Preencha e toque em **Enviar**. O resto fica como veio:

   | Campo | Valor |
   |---|---|
   | Broker | `fan-broker` |
   | Porta | `1883` |
   | Usuário | `home-assistant` |
   | Senha | a do passo 1 |

   A tela seguinte já mostra o "Ventilador" e pede a **Área**: escolha a mesma da luz. Volta atrás: apague a integração
   MQTT.

O Home Assistant expõe ventiladores aos assistentes por padrão. Então o Claude passa a ver e mandar neste pela
ponte, como na luz. Para tirar: **Configurações > Assistentes de voz > Expor**.

## O que ele nunca faz

- **Mandar no ventilador ao subir.** Reinício do Home Assistant, do broker ou do servidor não publica comando nenhum.
- **Guardar comando.** Ele sai sem retenção e com QoS 0: com o broker fora, é recusado na hora em vez de ir depois. Com
  a placa fora, o aparelho fica "indisponível" e não aceita comando. Uma exceção: logo depois que o broker reinicia,
  ele pode mostrar a velocidade antiga até a placa voltar (uns 80 s). Um comando nesse intervalo se perde, não vai
  depois.
- **Sair do ventilador.** O usuário `home-assistant` só escreve em `home/fan/speed/set` e só lê o estado do ventilador.

"Ligar" sem dizer a velocidade começa na 1, como a chave. Se já estiver na 2, fica na 2.

## Se algo falhar

- **"Falha ao conectar" na tela:** senha errada, ou o container fora da rede. O passo 2 refaz a ligação e diz qual foi.
- **Recriou o container do Home Assistant** (uma atualização, por exemplo): ele sai da rede. Repita o passo 2.
- **"Indisponível":** a placa está sem conexão. O painel do ventilador diz o mesmo.
- **O Home Assistant não sobe e diz `network ... not found`:** a pilha do ventilador foi derrubada com ele parado.
  Repita o passo 2 e depois `docker start homeassistant`.
