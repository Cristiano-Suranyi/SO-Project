# CloudIST — Parte 2 | 04. Integração, Git, testes e checklist de entrega

**Versão:** v1.0 FINAL — inclui a corrida TERM/reaper/notificação; calendário e divisão mantidos (19-11-2026).

**Usar com:** `00_ANALISE_TECNICA.md`, `01_PLANO_PESSOA_A.md`, `02_PLANO_PESSOA_B.md`, `03_INTEGRATION_CONTRACT.md`. **Prazo oficial:** 11-12-2026, 23h59. **Não é implementação:** comandos abaixo são instruções a executar **após** cada módulo existir.

## 1. Sequência comum com datas sugeridas

| Data-alvo | Marco | A entregou / prova | B entregou / prova | Integração conjunta |
|---|---|---|---|---|
| **19–21 nov** | M0 — Contrato conjunto (interno) | Aceitar `DC_RESERVE_*`, wire provisório, FIFO ownership | Aceitar `term_sent_at`, monitor e snapshot; esclarecer [D] | Revisão conjunta e commit M0 apenas do que estiver consensual |
| **22–25 nov** | M1 — Base compilável | API cliente + mock CONNECT/DEFINE/LIST | `configure/get_specs/define`, correções críticas | Testes de framing e ABI, compilação de ambos |
| **26–28 nov** | M2a — **Primeira integração REAL obrigatória** | Cliente e sessão única fazem CONNECT, DEFINE, LIST | `get_specs`, define e `snapshot_vms` com lista vazia/válida | **Até 28/11: CONNECT -> DEFINE -> LIST reais**, mesmo sem R/A/TIMEOUT |
| **29 nov – 1 dez** | M2b — Reserva e execução | R/A API, R cancelável com `poll(POLLHUP)` | `DC_RESERVE_OK/ERROR/RETRY`, RUN/reaper/cleanup | R -> L -> A, morte de cliente bloqueado à espera e libertação de recursos |
| **2–4 dez** | M3 — Concorrência e timers | Pool `max_clients`, fila condvar e SIGUSR1 cliente | Monitor único, TERM/KILL, grupos de processos | 2–3 clientes, reserva em RETRY, deadlines independentes, disconnect |
| **5–9 dez** | M4 — Testes intensivos | FIFO/I/O, SIGUSR1 durante `read` e `E`, Makefiles | Estado partilhado, reaper, TIMEOUT, `cpulimit` descendentes | 50–100 repetições, sanitizers, PC laboratório, regressão total |
| **10 dez** | Freeze | Correções pontuais, revisão oral | Correções pontuais, revisão oral | `main` estável; ZIP pré-final; declaração de honra |
| **11 dez, antes de 23h59** | Entrega | Verificar ficheiros | Verificar ficheiros | ZIP só fonte/headers/Makefiles; PDF da declaração; testar extração limpa e submeter |

**Nota:** a data é uma meta de coordenação, não bloqueio. Se M2 se atrasar, privilegiar *end-to-end* funcional antes de introduzir abstrações/otimizações.

## 2. Git: branches, contrato inicial e merge

### 2.1 Preparação inicial — fazer UMA vez em conjunto

O utilizador indicou a base da Parte 2 no commit `d246676`, com `main`, `joao-branch`, `suranyi-branch` sincronizadas, e `part1-archive` preservada. **Este commit não foi verificado no GitHub a partir dos ZIPs**; confirmar localmente com `git log -1 --oneline` antes de operações remotas.

```bash
git switch main
git pull --ff-only origin main
git status
# discutir contrato; acrescentar documentos de planeamento e só headers/ajustes M0 consensuais
# git add apenas ficheiros intencionalmente modificados
git commit -m "Agree CloudIST Part 2 integration contract"
git push origin main

# Cada elemento executa na sua máquina:
git switch joao-branch       # Pessoa B usa: git switch suranyi-branch
git fetch origin
git merge origin/main
git push origin joao-branch   # Pessoa B usa suranyi-branch
```

**Não** fazer rebase forçado de branches partilhadas nem editar `part1-archive`. Confirmar `git status` sem alterações antes dos merges. Arquivos `00..04` e o contrato podem permanecer no repositório de desenvolvimento, mas **não no ZIP final** se o enunciado só permitir código fonte e Makefiles.

### 2.2 Trabalho diário

- A cria commits A1/A2/A3/A4 apenas nos seus ficheiros; B cria B1/B2/B3/B4 nos seus. Cada commit deve compilar o âmbito que modifica; incluir testes de smoke.
- Partilhar *estado do contrato* com o colega quando necessário, sobretudo mudanças de headers, `Reservation`, `VMListEntry` e assinatura. Se uma mudança afeta ambos, fazer commit pequeno separado em `main` com ambos presentes, antes de novo desenvolvimento.
- Evitar edição simultânea de `common/common.h`, `common/protocol.h`, `cloudIst/main.c` e Makefiles. Quando B criar um novo `.c`, comunica a dependência e **A** modifica `cloudIst/Makefile`.
- Antes de integração: `git diff --check`, `make clean && make` no módulo pertinente, `git status`, commit e push.

### 2.3 Primeira integração / merges finais (simples)

Executar na máquina de um elemento, com alterações commitadas e pushed:

```bash
git fetch origin
git switch main
git pull --ff-only origin main
git merge --no-ff origin/suranyi-branch  # domínio B primeiro
git merge --no-ff origin/joao-branch     # comunicação A depois

# Se houver conflito: git status, editar manualmente, rever contrato;
# resolver só após rever ambos os lados e recompilar.
# git add <ficheiros_resolvidos>; git commit se necessário

make -C cloudIst clean && make -C cloudIst
make -C client clean && make -C client
# executar testes integrados da secção 4, antes de publicar
git diff --check
git status
git push origin main
```

**Poderá ser preciso adaptar comandos `git merge` ao caminho raiz real do repo**, mas as branches são as indicadas. Se um merge falhar e não houver confiança, `git merge --abort`, discutir, rever contrato e repetir; **não** usar `git reset --hard` para «resolver» sem confirmar estado. Se a integração inicial acontecer antes de A/B terminarem todas as etapas, voltar a propagar `main` às branches com `merge origin/main`, sem rebase obrigatório. Não fazer force-push.

## 3. Integração técnica por *vertical slices*

**V0 (wire mock):** cliente A envia bytes reais para mock server; servidor A aceita mensagens de mock client. Comparar `hexdump` e tamanhos do contrato. B usa `test_datacenter.c` isolado. Nenhuma metade espera pela outra.

**V1 (**até 28/11**, obrigatório):** `sessions` real chama `datacenter_get_specs`, `datacenter_define_VM` e `datacenter_snapshot_vms`; cliente real faz **CONNECT -> DEFINE -> LIST**. Mesmo `LIST` vazio valida wire e ownership do snapshot. **Não aguardar pela reserva, RUN ou TIMEOUT**. Registar SHA dos commits usados nos dois lados e resultado obtido.

**V1b (até 1/12):** ligar `reserve_for_client` (`OK/ERROR/RETRY`), `execute_for_client` e `disconnect_client`. Um R sem recursos mantém apenas o worker à espera de forma cancelável via `poll(POLLHUP)`; desligar cliente não pode deixar slot preso.

**V2 (concorrência):** `max_clients=1` e `max_clients=2`. Testar um cliente com reserva R que recebe `DC_RESERVE_RETRY`, outro que conclui VM e liberta capacidade, e morte abrupta do cliente em RETRY. A testa HUP a cada ~200 ms sem bloquear o domínio; validar pool fixo e buffer de condições.

**V3 (timeout):** cliente inclui PID em CONNECT e timeout na reserva; o monitor regista `term_sent_at`, envia SIGTERM e, quando necessário, SIGKILL não antes de dois segundos do TERM real; servidor sinaliza grupos incluindo descendentes do `cpulimit` e cliente recebe SIGUSR1. Validar corrida com disconnect, sem duplicar notificação ou deixar workloads órfãos.

**V4 (robustez):** kills abruptos, rollback, esgotar capacity, listas concorrentes, 100 repetições. Limpar resultados e preparar entrega.

## 4. Ambiente de ensaio e cenários manuais

### 4.1 Pré-condições

- Linux; GCC; `make`; POSIX pthreads/FIFOs; `cpulimit` instalado no ambiente real e com opções suportadas pelo binário da base (`-q -f -l ... -- ...`). Confirmar `command -v cpulimit` e `cpulimit --help`.
- Todos os comandos de cliente/servidor executados na mesma máquina e sistema de ficheiros (FIFO local).
- Usar paths de FIFO curtos (`<=39` bytes + `\0`), únicos por cliente e não ocupados por ficheiros alheios.
- A limpeza `/tmp/CloudIST` só deve ser feita em ambiente de testes próprio e **depois** de confirmar que não restam VMs necessárias; não apagar diretórios alheios.

**Fixtures de teste temporárias (fora da entrega):**

```bash
mkdir -p /tmp/so_inputs
cat > /tmp/so_vm_short.sh <<'SH'
#!/bin/sh
sleep 1
SH
cat > /tmp/so_vm_long.sh <<'SH'
#!/bin/sh
sleep 10
SH
cat > /tmp/so_vm_ignore_term.sh <<'SH'
#!/bin/sh
trap '' TERM
while :; do sleep 1; done
SH
chmod +x /tmp/so_vm_*.sh
```

Estas fixtures usam paths absolutos e são intencionalmente simples. Confirmar se `cpulimit` segue scripts shell e limita/sinaliza o grupo inteiro.

### 4.2 Smoke test cliente-servidor

**Terminal 1:**

```bash
cd cloudIst
make clean && make
./cloudIST 2 4 8 2.0 4 2 /tmp/so_reg
```

**Terminal 2 (usar a sintaxe final proposta, após confirmar com docente):**

```bash
cd client
make clean && make
./client 10 /tmp/so_req10 /tmp/so_resp10 /tmp/so_reg
# Depois introduzir, uma linha de cada vez:
# D T1 /tmp/so_inputs /tmp/so_vm_short.sh 1 1 0.5
# R R1 5 T1 2 1
# L
# A R1
# E 1500
# L
# Q
```

**Resultado esperado:** specs correctas; R produz 2 VMs `RESERVED`; A inicia-as; L reflete RUNNING durante execução e deixa de as mostrar após conclusão e reaping (pode haver atraso curto do reaper). `E 1500` não chega ao servidor. `Q` liberta o slot e remove os FIFOs do cliente. Os paths e o nome do executável devem coincidir com o Makefile final.

**Extensão multi-cliente:** abrir terminal 3 com ID=11 e FIFOs diferentes; definir `T2`, reservar `R2`, fazer L enquanto cliente 10 corre. Esperado: ambos veem todas as VMs; owner de cada VM é correto no wire e recursos são partilhados.

## 5. Matriz de testes completa por requisito

Legenda: **A** pode executar sozinho, **B** sozinho, **I** precisa de integração. `[ ]` serve de checklist real para ir assinalando.

### 5.1 Linha de comandos, API e protocolo

- [ ] **A** servidor rejeita argc incorreto, valores zero ou inválidos; 6º parâmetro é `max_clients`, 7º FIFO de registo (não input dir).
- [ ] **A** cliente aceita stdin/`.conf`, rejeita `.conf` inexistente e client_id que excede `INT_MAX`, verifica 40 bytes/paths.
- [ ] **A** `mkfifo` cria request e response e o servidor cria o FIFO registo; cleanup correto, não destrói ficheiros preexistentes.
- [ ] **A** o CONNECT de dois clientes simultâneos não mistura bytes; um write atómico <= `PIPE_BUF`.
- [ ] **A** CONNECT retorno `result=0` e 4 especificações; se result não zero ou read falhar, retorno 1.
- [ ] **A** DEFINE campos e tamanhos corretos; ambos os caminhos `[1024]` e ID `[40]` com padding `\0`.
- [ ] **A** RESERVE 1, N=32 e 33 items; valores `size_t`; campo `timeout_seconds` serializado segundo contrato acordado.
- [ ] **A** RUN ID[40] exato; LIST conta registos e lê `vm_id[44]`, `type_id[40]`, `int client_id`, `size_t server_id`, `char state`.
- [ ] **A** DISCONNECT só envia opcode 2, não bloqueia à espera de resposta; Q/EOF/desligar no fim do `.conf`.
- [ ] **A** comando `E 300` espera ~300 ms no cliente, sem pedido FIFO; H e comentários tratados localmente.
- [ ] **I** cliente e servidor trocam vários D/R/A/L na mesma sessão sem desincronização; respostas correspondem ao último pedido.

### 5.2 Estado, reservas e listagem

- [ ] **B** D com tipo válido funciona; D duplicado retorna erro; tipo global usado por outro cliente.
- [ ] **B** R de tipo inexistente, quantidade zero, servidor 0 e servidor N+1 falham sem deadlock.
- [ ] **B** consumo exatamente no limite de recursos e `MAX_HOSTED_VMS` funciona, excesso é rejeitado/espera conforme classe de erro.
- [ ] **B/I** reserva estruturalmente impossível ou duplicada devolve `DC_RESERVE_ERROR` sem bloquear; recurso temporariamente ocupado devolve `DC_RESERVE_RETRY` sem alterar estado. A só envia resultado final 0/1 ao cliente.
- [ ] **A/I** cliente morto por `SIGKILL` durante R em RETRY: `POLLHUP` detetado em tempo limitado, worker volta ao pool, sem reserva/recursos fantasmas.
- [ ] **B** reserva 1 por sessão: outro R após primeiro R bem-sucedido dá erro, mesmo se A já executado; R falhado pode ser repetido.
- [ ] **I** A só executa reserva própria; `A <id>` de outro cliente retorna erro.
- [ ] **I** se dois clientes usarem o mesmo ID de reserva, o comportamento implementado segue a interpretação aprovada (proposta: namespaces por dono).
- [ ] **I** LIST de cliente sem reserva mostra também VMs de outros clientes, RESERVED e RUNNING.
- [ ] **B** LIST enquanto reaper liberta uma VM não provoca use-after-free; snapshot é consistente.
- [ ] **I** disconnect com reserva PENDING remove todas as VMs dela, devolve recursos e mantém VMTypes.
- [ ] **I** disconnect com RUNNING não mata VMs; recursos voltam após saída natural ou timeout.
- [ ] **B** `reservation_apply` que falha a meio não grava reserva nem deixa VM/recurso preso; simular falha de memória se possível.
- [ ] **B** `spawn_all_vms` que falha a meio não cria contadores e recursos inconsistentes; testar com harness onde viável.

### 5.3 Concorrência, filas e falhas abruptas

- [ ] **A/I** `max_clients=1`: cliente 2 só consegue completar CONNECT quando cliente 1 termina.
- [ ] **A/I** `max_clients=2`: 3 clientes, máximo 2 sessões ativas; 3º aguarda e entra após cleanup.
- [ ] **A/I** servidor cria exatamente N workers na inicialização e não cria thread por cliente.
- [ ] **A** fila com `pthread_mutex_t`, `pthread_cond_t`, `while` e sem espera ativa; não há perda de sinais/notificações.
- [ ] **I** cliente fecha FIFO request sem DISCONNECT: worker recebe EOF e fica livre; reserva PENDING é cancelada, RUNNING continua.
- [ ] **I** durante R em `DC_RESERVE_RETRY`, cliente fecha o FIFO sem enviar DISCONNECT: worker observa HUP sem precisar de uma leitura ou resposta pendente, e libera slot para outro CONNECT.
- [ ] **I** cliente recebe `SIGTERM`/`SIGKILL` durante R ou A: servidor sobrevive e eventualmente liberta sessão.
- [ ] **A/I** cliente morre após CONNECT escrito mas antes de abrir FIFOs: worker não bloqueia indefinidamente em `open`.
- [ ] **I** cliente fecha FIFO response antes de receber resposta: servidor não morre com SIGPIPE e liberta worker.
- [ ] **I** D/R/L concorrentes de vários clientes, mais reaper, não quebram `DataCenter.lock` nem os arrays.
- [ ] **I** sessões simultâneas usam FIFOs próprios e nunca cruzam respostas.

### 5.4 TIMEOUT e sinais

- [ ] **A** `R` lê `TIMEOUT` como `unsigned int`, em segundos; não trunca valor acima `UINT_MAX`.
- [ ] **I** CONNECT inclui PID na posição/tipo acordados, sem mudar assinatura pública `cloudIst_connect`.
- [ ] **B** timer começa em A, não em R; `sleep 1` com timeout 3 termina sem sinal (interpret. proposta).
- [ ] **B/I** `sleep 10`, timeout 1: SIGTERM após ~1 s; processo sai; cliente notificado SIGUSR1 e faz disconnect.
- [ ] **B/I** script que ignora SIGTERM, timeout 1: guardar instante real de SIGTERM e confirmar SIGKILL **não antes de `term_sent_at + 2 s`**; nem wrapper `cpulimit` nem workload ficam vivos.
- [ ] **B/I** dois clientes com reservas TIMEOUT diferentes: um único monitor compara dois deadlines independentes sem rearmar `alarm` global. Confirmar com docente se é obrigatório handler do servidor.
- [ ] **B** uma VM acabou, outra resiste: só as VMs persistentes recebem sinais; estado é atualizado sem duplicação.
- [ ] **B/I — REGRESSÃO CRÍTICA:** SIGTERM termina imediatamente a **última VM**; reaper recolhe-a **antes** de o monitor resolver SIGUSR1. A reserva expirada (dono, PID, flags, PGIDs) permanece válida até `timeout_notification_resolved=1`; cliente ainda ligado recebe **exatamente um** SIGUSR1. Recursos e memória são libertados uma vez, sem corrida, leak ou double-free.
- [ ] **B/I — VARIANTE DISCONNECT:** após TERM e reaper, antes da decisão de notificar, A chama `datacenter_disconnect_client`; monitor **não envia** SIGUSR1, marca notificação resolvida e a reserva é finalmente libertada.
- [ ] **I** cliente já saiu e VMs ficaram RUNNING: timeout continua, **não** sinaliza o PID de cliente desligado. Testar corrida entre `datacenter_disconnect_client` e `SIGUSR1`: check+kill sem janela de unlock, no máximo 1 notificação.
- [ ] **A/I** SIGUSR1 chega durante `read` ou `E`: mensagem em `stderr` e desconexão em fluxo normal, não dentro do handler.
- [ ] **I** teste TIMEOUT=0 conforme regra professor; `UINT_MAX` sem overflow de relógio.
- [ ] **B** corrida no limiar do deadline: VM/grupo acabado antes do prazo não recebe sinal espúrio; sem kill de PID/PGID errado.
- [ ] **B/I** o wrapper `cpulimit` termina antes do workload descendente: monitor continua a seguir o PGID e termina o trabalho persistente; não basta `waitpid` do wrapper.
- [ ] **I** docente confirmou (ou equipa registou como risco aberto) sintaxe R, extensão PID CONNECT, posição TIMEOUT RESERVE e significado de «signal handler».

**Caso dirigido T-RM-01 — última VM termina durante o SIGTERM (obrigatório):**

1. Preparar cliente conectado com R `TIMEOUT=1` e uma VM de teste que **trata SIGTERM terminando imediatamente** (não ignora SIGTERM); captar sinais recebidos e `stderr` do cliente.
2. Executar A e observar o instante em que o monitor envia SIGTERM. Fazer com que o reaper recolha a **última VM antes da próxima passagem do monitor**, por repetição com workload muito curto ou, se necessário, por barreira/instrumentação **apenas num harness de teste privado de B**.
3. Confirmar, no intervalo entre recolha e resolução da notificação, que a reserva expirada **ainda existe** e preserva `owner_pid`, flags e metadados; confirmar **um único SIGUSR1**, mensagem em `stderr` e disconnect do cliente.
4. Após encerramento, confirmar `dc->reservations` sem a reserva, ausência de processos/grupos, contadores e recursos restaurados; repetir **50–100 vezes** e procurar UAF, double-free e leaks com sanitizers/Valgrind.
5. Repetir forçando disconnect **entre** a recolha da última VM e a decisão do monitor. Esperado: **zero SIGUSR1**, `timeout_notification_resolved=1` (notificação dispensada), cleanup completo; repetir em concorrência com LIST.

**Critério de aprovação:** nenhum desaparecimento prematuro do registo, nenhum sinal perdido/duplicado, nenhum sinal após disconnect já observado pelo servidor e nenhuma libertação dupla. Não transformar a barreira de testes em dependência do código entregue.

### 5.5 Recursos do sistema, build e estabilidade

- [ ] **A** `read_all`/`write_all` tratam `EINTR` sem perder campo, `read()==0` termina sessão corretamente; `EPIPE` não mata servidor.
- [ ] **B** não há memory leaks nem double-free em cancelamento e reaper; sem filhos órfãos devido a sinais sobre `cpulimit`.
- [ ] **I** teste repetido 50–100 vezes sob `max_clients=2` não falha intermitentemente.
- [ ] **A/I** `make clean && make` separado para `cloudIst` e `client`; segundo `make` sem rebuilds inesperados.
- [ ] **I** compilar e executar num PC de laboratório ou ambiente equivalente a Linux da cadeira.
- [ ] **I** `make clean` remove todos os ficheiros gerados de compilação nas duas pastas, sem remover fontes.

## 6. Medir e investigar concorrência

**Protocolo de depuração:** cada falha deve ter: (1) comando exato de servidor, (2) IDs e linhas `.conf` dos clientes, (3) log `stderr` de cada processo, (4) `git log -1 --oneline`, (5) reprodução mínima, (6) qual módulo é proprietário. Não alterar duas áreas ao mesmo tempo sem reproduzir.

**Verificação prática:**

```bash
# Ver FIFOs relevantes, e se são realmente FIFOs:
ls -l /tmp/so_reg /tmp/so_req10 /tmp/so_resp10

# Ver processos e possíveis workloads que ficaram vivos:
ps -ef | grep -E 'cloudIST|cpulimit|so_vm_' | grep -v grep

# Compilar com UBSan padrão de base:
make -C cloudIst clean && make -C cloudIst
make -C client clean && make -C client

# Se houver Valgrind disponível (testar sessão curta controlada):
valgrind --leak-check=full ./cloudIst/cloudIST 1 4 8 2.0 4 1 /tmp/so_reg
```

**Sanitizers:** ASan/UBSan úteis para ponteiros/overflow, mas ASan e `fork`/`cpulimit` geram diagnósticos que devem ser interpretados por processo. ThreadSanitizer (`-fsanitize=thread`) deve ser usado numa build separada, sem misturar com ASan e verificando limitações de ambiente. Não usar o timeout das ferramentas de análise como substituto de timeout da reserva.

**Resíduos de FIFO:** com SIGKILL no cliente, ele **não consegue chamar `unlink`**; podem restar FIFOs por ele criados no filesystem. O requisito de cleanup do servidor aplica-se ao **estado de sessão e recursos do servidor**; o harness de teste pode eliminar paths de FIFOs órfãos **após confirmar não haver processo legítimo a utilizá-los**. Não confundir resíduos de caminhos com uma sessão ainda ocupada.

## 7. Revisão em pares: o que cada um deve testar no código do outro

**A revê B:** interfaces do contrato; READS de `Reservation` sem lock; dados que B entrega no snapshot; status de timeout e posse; se `datacenter_disconnect_client` é idempotente; libertações após SIGKILL.

**B revê A:** wire bytes, `CONNECT` atómico, ordem de `open`, `O_RDONLY|O_WRONLY` e EOF, no `O_RDWR` errado; limites de `max_clients`; `pthread_cond_wait` com `while`; `SIGUSR1` fora de operações não seguras; limpeza quando `write` falha.

**Ambos:** teste end-to-end D/R/A/L com um e dois clientes e explicação oral de um caso de morte abrupta. Se algum não souber explicar uma função, devem estudá-la/refatorá-la antes de aceitar a versão final.

## 8. Checklist de submissão (10–11 dez)

- [ ] Resolver com o docente as ambiguidades críticas assinaladas no contrato; até lá manter marcada **[D] compatibilidade não confirmada**, sem as apresentar como requisitos comprovados.
- [ ] Verificar `git status` limpo na `main`; nenhum merge/conflito por resolver.
- [ ] Compilar **a partir de cópia limpa**: `make -C cloudIst` e `make -C client`.
- [ ] Executar uma reserva completa com `.conf` e outra em stdin; depois teste de `max_clients=2` e timeout com SIGKILL.
- [ ] Correr `make clean` em ambas as pastas; confirmar `find . -name '*.o'` vazio e sem binários.
- [ ] Criar ZIP **apenas com fontes `.c/.h` e os Makefiles** (e a estrutura de diretórios que os headers exigem); verificar `unzip -l`. **Não** incluir `.git`, executáveis, `*.o`, logs, fixtures, FIFOs, `*.conf` de testes nem os documentos de planeamento se interpretado literalmente o enunciado.
- [ ] Preparar **PDF separado da declaração de honra** (p. 8) com nomes/números/curso, ferramentas IA e uso concreto, data e assinaturas; nunca omitir referência a ferramentas utilizadas.
- [ ] Entregar ficheiros através do Fénix **antes de 11/12/2026 23h59** e confirmar recibo de submissão.
- [ ] Cada elemento compreende e sabe explicar **toda a implementação**, inclusive trechos inicialmente desenvolvidos pelo colega; código original do grupo e uso de IA de acordo com declaração.

## 9. Condições de stop-ship

Não entregar só porque compila. **É prioritário ter a integração CONNECT/DEFINE/LIST documentada até 28/11.** Bloqueiam a entrega: cliente que congela ao conectar, 3.º cliente atendido como ativo com limite 2, `SIGPIPE` a terminar o servidor, reserva de outro cliente executável, recursos não devolvidos no disconnect, corrida reaper/list, timeout que mata só o `cpulimit` mas deixa workload vivo, SIGUSR1 sem cleanup, `make clean` incompleto, ZIP com binários ou declaração de honra ausente.
