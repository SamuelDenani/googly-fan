# A estufa no broker do ventilador

O servidor da [estufa](https://github.com/SamuelDenani/estufa) usa este broker, em vez de subir outro na mesma porta. O
usuário dele, `greenhouse-core`, só alcança `greenhouse/#`: não vê o ventilador nem manda nele. Para reabrir:

```sh
nvim ~/Code/googly-fan/docs/greenhouse.md
```

```
servidor da estufa (container) → porta 1883 do desktop → broker
```

**Estado em 30/12:** só o código. Sem o segredo do passo 1, o usuário não existe.

## Ligar

1. **Bitwarden, no site:** um segredo gerado lá mesmo, só letras e números, até 64, guardado com o mesmo valor em dois
   projetos. São dois porque um segredo só fica em um projeto, e cada lado lê só o seu.

   | Projeto | Nome |
   |---|---|
   | `googly-fan` | `MQTT_PASSWORD_GREENHOUSE_CORE` |
   | o que a estufa lê | `ESTUFA__MQTT_PASSWORD_CORE` |

2. **Terminal do desktop, na WSL.** Pede a senha do `sudo`. O broker reinicia, a placa reconecta em até uns 80 s e o
   ventilador não para:

   ```sh
   cd ~/code/googly-fan && git pull --ff-only && ./deploy/up.sh
   ```

   Volta atrás: apague o segredo do projeto `googly-fan` e repita este passo.

A estufa não precisa de endereço: sem `MQTT_URL`, ela procura a 1883 da própria máquina. Isso pede o `MQTT_BIND` daqui no
padrão, que é também o que a placa usa.

## Quando houver uma placa

Cada placa entra com um usuário igual ao `node_id` dela. O `acl` já dá a ela só os tópicos com o próprio nome. Falta criar o
usuário, como os opcionais de `deploy/mosquitto/entrypoint.sh`: senha no Bitwarden, uma linha no `compose.yaml` e o nome no
`up.sh`.
