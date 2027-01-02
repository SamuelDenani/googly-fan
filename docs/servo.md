# O servo do giro

Um micro servo (SG90) puxa ou solta o pino da oscilação da cabeça. O app tem um botão para cada lado, e o
comportamento está em [mqtt-contract.md](mqtt-contract.md#servo-arm).

**Estado em 02/01/2027:** testado só com a placa simulada. Nada foi gravado na placa.

## Ligação

Com o ventilador **fora da tomada**:

| Fio do SG90 | Vai em |
|---|---|
| Laranja (sinal) | `D6` da placa |
| Vermelho | `+` de uma fonte de 5 V só dele, de 1 A ou mais |
| Marrom (GND) | `-` dessa fonte **e** um `G` da placa |

- Nunca no `3V` nem no `VU` da placa: na partida o servo puxa corrente demais e pode reiniciar a placa.
- Um capacitor de 470 µF ou mais entre o `+` e o `-`, perto do servo, ajuda na partida.
- Fios longe da parte de rede.

## Gravar

O servidor sobe antes da placa: a versão antiga do broker recusa os tópicos do servo, sem avisar ninguém.

1. **Desktop, na WSL:**

   ```sh
   cd ~/code/googly-fan && git pull --ff-only && ./deploy/up.sh
   ```

2. **Placa, no terminal do Mac (fish), por Wi-Fi.** O ventilador para durante a gravação e volta na última velocidade. Os
   comandos são os do passo 3 de [electrowright.md](electrowright.md#ver-ao-vivo), e por lá também se volta atrás.

Entre um passo e outro, o app funciona igual e mostra "Falta atualizar a placa" no lugar do servo.

## Primeira vez

1. Ligue com o braço no meio do curso, como já foi ajustado na mão. A placa não mexe nele até o primeiro comando.
2. No app, **Ajustar → Meio**. Se ele andar, acerte o meio pelo controle, salve e aperte **Meio** de novo.
3. **Subir** e **Descer** andam 15° para cada lado. Trocados? **Inverter os lados**.
4. Aumente de 5 em 5 graus, salvando e testando, até o pino engatar e soltar. O máximo é 60° para cada lado.

## Segurar ou soltar

Por padrão a placa corta o sinal 1 s depois de chegar, porque o SG90 parado fazendo força esquenta e pode queimar. Solto, só o
atrito das engrenagens segura o braço. Se a mola o empurrar de volta, ligue **Continuar segurando** e confira se ele esquenta.

## O que a placa não sabe

O SG90 não diz onde está. Se alguém virar o braço na mão, ou se a luz cair no meio do caminho, o primeiro movimento depois
disso começa com um tranco. Alguns também dão um tranco próprio quando os 5 V ligam, e isso não depende da placa.
