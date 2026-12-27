# Pendências (dependem de você)

Os passos estão em [docs/deploy.md](docs/deploy.md).

| O quê | Por quê | Onde |
|---|---|---|
| Criar os 2 segredos e o token no Bitwarden | não gero nem gravo segredo | deploy.md A1 |
| Subir a pilha e o `tailscale serve` | pediu para eu não subir nada | deploy.md A2, A3 |
| Escolher a máquina (Mac ou WSL) | no WSL a rede NAT pode barrar a placa; lá o repo precisa de um remoto | deploy.md A2 |
| Revisar a fiação de rede | eu não vejo a montagem | skill, "Segurança na rede elétrica" |
| Gravar a placa e configurar o portal | pediu para eu não gravar | deploy.md B |
| Ligar a chave (D5 e G) e o carregador 5 V | montagem é sua | deploy.md B4 e "Alimentação da placa" |
| Confirmar o comportamento da chave | escolhi: abrir desliga, só a mudança manda, no boot a posição não conta, volta a última velocidade | deploy.md B4 |
| Publicar o MCP (token, túnel, conector) | a conta é sua, e abre o ventilador para a internet | deploy.md C |
| Decidir onde fica o botão | o portal só abre pelo botão do D3, que fica preso dentro do ventilador | deploy.md B5 |
| Criar o `FAN_TS_AUTHKEY`, ligar o perfil `tailnet` no desktop e desligar a expiração da chave do nó `fan` | a conta do Tailscale e o cofre são seus | deploy.md A3 |
| No desktop: dar à conta de máquina da ponte **leitura** no projeto do ventilador e criar `deploy/.env` com o `BWS_PROJECT_ID` | o `up.sh` usa o token que a ponte já guardou; o cofre é seu | deploy.md A2 |
