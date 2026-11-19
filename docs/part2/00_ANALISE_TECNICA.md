# CloudIST — Parte 2 | 00. Análise técnica da base oficial

**Adenda v1.0 FINAL — 19-11-2026:** mantém-se a análise da base, a divisão A/B e o calendário. A regra de retenção de reservas expiradas e a sincronização monitor/reaper ficam formalizadas em `03_INTEGRATION_CONTRACT.md`, §7, e no plano da Pessoa B. As posições de PID/TIMEOUT e a exigência de handler no servidor continuam [D].

**Estado:** plano, não implementação. **Base inspecionada:** `Projeto-SO-Parte 2.pdf` (8 páginas), `Base_servidor.zip` (14 ficheiros), `Client.zip` (11 ficheiros). **Data:** 19-11-2026. **Entrega:** 11-12-2026, 23h59.

> **Fontes e hierarquia:** `E` = requisito textual do enunciado (página indicada); `B` = observação verificada nos ficheiros distribuídos; `P` = decisão proposta pelo grupo, ainda não implementada; `D` = dúvida a esclarecer. Não confundir uma proposta com exigência do professor.

## 1. O que muda relativamente à Parte 1

O servidor deixa de percorrer diretórios de `.conf`: é um processo autónomo que atende **processos clientes independentes** através de **named pipes**. O cliente faz parsing do `.conf`/stdin, aplica localmente `E` (esperar) e chama uma API que codifica pedidos binários. O servidor partilha tipos de VM e recursos físicos entre sessões, e cada worker gere uma sessão. No exercício 2, as VMs de uma reserva só podem executar durante um `TIMEOUT` de segundos, com SIGTERM, eventual SIGKILL 2 s depois e notificação SIGUSR1 ao cliente (E, pp. 1–7).

**Invocações exigidas (E, pp. 1–2):**

```text
./cloudIST <SERVERS> <RAM> <DISK> <CPU> <cores-da-máquina-local> <max_clients> <nome_FIFO_registo>
./client <id_do_cliente> <FIFO_request> <FIFO_response> <FIFO_registo> [ficheiro_input]
```

No código base, `cloudIst/main.c:17-54` ainda interpreta `argv[6]` como `input_dir` e `argv[7]` como `num_workers`. A contagem `argc == 8` mantém-se, mas a semântica destes dois argumentos MUDA. A grafia do executável do Makefile é `cloudIST`, embora o enunciado escreva `CloudIST`; confirmar expectativas dos testes sem renomear arbitrariamente.

```mermaid
flowchart TD
    C1[Processo cliente 1] -->|CONNECT atómico| R[FIFO de registo]
    C2[Processo cliente 2] -->|CONNECT atómico| R
    R --> H[Anfitriã / produtora]
    H --> Q[Buffer limitado + mutex + cond]
    Q --> W1[Worker 1 / consumidor]
    Q --> WN[Worker N / consumidor]
    W1 <-->|FIFO pedido e FIFO resposta| C1
    WN <-->|FIFO pedido e FIFO resposta| C2
    W1 --> DC[DataCenter partilhado]
    WN --> DC
    DC --> REAPER[Thread waitpid / reaper]
    DC --> TIMER[Controlo de TIMEOUT]
    TIMER -->|SIGTERM / SIGKILL| VMS[Processos das VMs]
    TIMER -->|SIGUSR1| C1
    REAPER --> DC
```

**Limite:** `max_clients` é o número de sessões simultaneamente ativas, não o número de processos que podem esperar na fila. Devem existir exatamente `max_clients` workers criados **no arranque** (E, pp. 6–7). A anfitriã pode ser a thread principal. Workers são distintos das antigas threads de leitura de `.conf`.

## 2. Inventário real e estado de implementação

| Ficheiro | O que já existe (B) | Mudança necessária (E/P) | Responsável proposto |
|---|---|---|---|
| `cloudIst/main.c` | CLI anterior, `datacenter_init`, `datacenter_run`, `datacenter_destroy` | Nova CLI, configurar recursos, criar FIFO de registo, arrancar workers/loop anfitrião, cleanup | A |
| `cloudIst/datacenter.c` | Mutex global, reaper `waitpid(-1)`, processador `.conf`, definições/reservas/execução/listagem em stdout | Configuração sem diretório, lógica por cliente, snapshot para LIST, coordenação timer/reaper | B |
| `cloudIst/datacenter.h` | `DataCenter`, API de Parte 1 | Novas funções de domínio acordadas em contrato | B |
| `cloudIst/datacenter_utils.c` | Validação/aplicação/remoção de reservas e VMs, criação de diretórios, `fork`/`cpulimit`, `waitpid` auxiliar | Ownership de reservas, cleanup de pendentes, robustez concorrente, grupos de processos e timeout | B |
| `cloudIst/datacenter_utils.h` | Declarações auxiliares da Parte 1 | Adaptar assinaturas internas usadas por B; A não deve depender delas | B |
| `cloudIst/parser.c/.h` | Parser de `.conf` do servidor legado, inclui parse dos argumentos | Não é o parser das mensagens FIFO; manter só se necessário para parse da CLI ou remover código legado com cuidado | B, se necessário; A só chama parsing de argumentos existente |
| `cloudIst/resources.c/.h` | `resources_can_fit`, `add`, `sub`, `equal`, validação CPU | Reutilizar, sem alterações previstas | B, se estritamente necessário |
| `cloudIst/Makefile` | Compila `cloudIST`, `parser`, `datacenter`, utils e `filesystem` | Ligar novo módulo `sessions.o`; corrigir alvo `filesystem.o`; `clean` | A |
| **`cloudIst/sessions.c/.h`** | **Não existem** | Anfitriã, fila, workers, leitura/escrita do protocolo, isolamento das sessões | A |
| `client/client.c` | Valida CLI, abre `.conf`, connect, loop, disconnect; `Q`/EOF | Gestão robusta de erro/sinal, `SIGUSR1`, limpeza de descritores e FIFO | A |
| `client/api.c` | Helpers de impressão e `send_command`; seis funções API são stubs com TODO | Serialização completa CONNECT/DISCONNECT/DEFINE/RESERVE/RUN/LIST | A |
| `client/api.h` | Assinaturas obrigatórias, `Opcode` com CONNECT=1...LIST=6, NOOP=7 | Preservar assinaturas; referenciar constantes canónicas comuns | A |
| `client/parser.c/.h` | Parsing de D/R/A/L/E/H/Q e `.conf` | Acrescentar `TIMEOUT` a `R`; remover debug prints; validar overflow | A |
| `client/Makefile` | Compila cópia local do filesystem | Apontar a `common/` sem objeto partilhado entre builds | A |
| `client/common.h`, `constants.h`, `filesystem.c/.h` | Cópias byte-a-byte **idênticas** a `common/` dos ZIPs | Consolidar a fonte única: `common/` (não editar cópias) | A na preparação comum |
| `common/common.h` | `Resources`, `VMType`, `VM`, `Server`, `Reservation`; `VM.client_id` já existe com TODO | Acrescentar campos mínimos de reserva/timeout/ownership; incluir `<pthread.h>` explicitamente | B, estrutura congelada no M0 |
| `common/constants.h` | Limites de strings/VMs/reservas | Reutilizar constantes; preservar larguras | A no M0 apenas se necessário |
| `common/filesystem.c/.h` | `read_all`, `write_all`, gestão de pastas | Adaptar `EINTR` e tratar operações incompletas | A |
| **`common/protocol.h`** | **Não existe** | Centralizar opcodes e tipos wire simples, se adotado | A no M0 |

### 2.1 APIs que EXISTEM de facto

- Servidor: `datacenter_init`, `datacenter_destroy`, `datacenter_run`, `datacenter_define_VM`, `datacenter_reserve`, `datacenter_execute`, `datacenter_list`, `datacenter_wait`, `datacenter_printf` (`datacenter.h`).
- Internas: `VMType_exists`, `reservation_validate`, `reservation_try_apply`, `find_pending_reservation`, `vm_destroy`, `reservation_destroy`, `vm_prepare_directory`, `spawn_vm_child`, `spawn_all_vms`, `wait_for_all_vms` (`datacenter_utils.h`).
- Recursos: `resources_cpu_is_integer`, `resources_can_fit`, `resources_add`, `resources_sub`, `resources_equal` (`resources.h`).
- Cliente: assinaturas `cloudIst_connect`, `cloudIst_disconnect`, `cloudIst_define`, `cloudIst_reserve`, `cloudIst_run`, `cloudIst_list_vms`, `send_command` (`api.h`); **as seis operações da API não estão efetivamente implementadas** (`api.c:45-98`). `send_command` e os helpers de impressão existem.
- Utilitários: `read_all` e `write_all` estão implementados em `common/filesystem.c:50-81`, com valores de retorno **1 = sucesso, 0 = EOF (read), -1 = erro**; não seguem convenção 0=sucesso das APIs de negócio.
- `client/parser.h` declara `parse_commands` e `print_uint`, mas nenhuma implementação correspondente foi encontrada em `client/parser.c`. Não são chamados atualmente; não assumir que existem.

### 2.2 Estado das estruturas

- `Resources {size_t ram, disk; double cpu;}`; capacidades por servidor.
- `VMType {char id[40], input_folder[1024], exec_path[1024]; Resources required;}`.
- `VM {char id[44], VMType *type; Server *server; pid_t pid; VMState state; int client_id;}`. O campo `client_id` já existe mas não é preenchido em `reservation_apply` (`datacenter_utils.c:145-163`).
- `Server` armazena disponibilidade e `hosted_vms[128]`; existe `pthread_mutex_t lock`, mas a implementação relevante usa o **mutex global** `DataCenter.lock`, não locks individuais por servidor.
- `Reservation {id[40], items[32], items_count, vms[128], num_vms, running_vms, state}`; ainda **não contém timeout nem dono**.
- `DataCenter` contém array de tipos (`128`), reservas (`256`), servidores no heap, mutex global, flag `running`, thread `waiter_tid`, `local_cores`; não contém pool de sessões.

## 3. Requisitos obrigatórios — Exercício 1, checklist exaustiva

### 3.1 Infraestrutura e sessão (E, pp. 1–4)

- [ ] Servidor autónomo com **sete** argumentos depois do executável, interpretados pela ordem do enunciado.
- [ ] Cria FIFO de registo no pathname fornecido pelo utilizador (não diretório `.conf`).
- [ ] Cliente aceita ID, FIFO request, FIFO response, FIFO registo e `.conf` opcional; sem `.conf` usa stdin.
- [ ] Cliente cria ambos os FIFOs de sessão com `mkfifo`; nomes com até 40 bytes **incluindo `\0`**.
- [ ] CONNECT envia paths dos dois FIFOs e `client_id`; identificação da sessão via ID único (pressuposto do enunciado).
- [ ] CONNECT devolve `result` e especificações: número de servidores, RAM, disk, CPU; cliente usa `pretty_print_cloud_specs`.
- [ ] Os comandos D/R/A/L são executados no **servidor** e devolvem resultado à API do cliente.
- [ ] `E` (esperar) executa-se **apenas no cliente**; `H` é ajuda local; `Q` termina a sessão via DISCONNECT.
- [ ] `.conf` terminado/EOF -> disconnect, stdin -> `Q`/EOF tratado de forma segura.
- [ ] DISCONNECT **não recebe resposta** conforme tabela; fecha descritores e remove apenas FIFOs de sessão do cliente; servidor liberta estado da sessão.
- [ ] Detecta EOF quando cliente morre abruptamente e liberta o slot de sessão; não mata VMs já em execução.
- [ ] Ao desligar, anula reserva **não executada**, devolvendo recursos; mantém tipos de VM definidos globalmente e VMs em execução.
- [ ] Cada sessão faz **no máximo uma reserva com sucesso** (mesmo que se executem vários comandos); só executa a sua reserva.
- [ ] Tipos de VM partilhados entre todos os clientes, permitindo D por um e R por outro.
- [ ] LIST de **todas as VMs alocadas** em todos os servidores, incluindo RESERVED e RUNNING, com `client_id` de origem no protocolo de resposta.
- [ ] `result == 0` -> retorno API 0; `result != 0` -> retorno API 1.

### 3.2 Etapa 1.1 — uma sessão (E, p. 6)

- [ ] Anfitriã processa uma sessão do início ao fim, sem pool; usa FIFOs e protocolo verdadeiros.
- [ ] D/R/A/L, `E`, `Q`, EOF e falhas de cliente testados com comandos simples e `.conf` adaptados da Parte 1.
- [ ] O projeto nesta etapa **não precisa** de incluir o comportamento concorrente final, mas já deve usar contratos compatíveis.

### 3.3 Etapa 1.2 — sessões concorrentes (E, pp. 6–7)

- [ ] Pool com exatamente `max_clients` threads trabalhadoras criado na inicialização do servidor.
- [ ] Uma anfitriã lê CONNECT do FIFO de registo e introduz pedidos no buffer limitado.
- [ ] Workers extraem pedidos, dedicam-se a uma sessão e depois voltam à espera de sessão.
- [ ] Buffer produtor-consumidor protegido por `pthread_mutex_t` + `pthread_cond_t` (pelo menos `not_empty`, preferencialmente `not_full`).
- [ ] Nunca mais de `max_clients` sessões **ativas**; quando esgotado, novas ficam pendentes e anfitriã bloqueia quando a fila fica cheia.
- [ ] Clientes independentes e comandos sequenciais por cliente, mas múltiplas sessões em simultâneo.
- [ ] Sincronizar acesso a tipos de VM, reservas, recursos, VMs, reaper, timeout; não segurar mutex global durante operações FIFO bloqueantes nem durante o sono de um worker.

## 4. Requisitos obrigatórios — Exercício 2 (E, p. 7)

- [ ] `R` recebe mais um `unsigned int TIMEOUT` **em segundos**; não confundir com `E`, cujo tempo é em **milissegundos**.
- [ ] O tempo de execução da reserva é contado quando as VMs começam a executar (interpretação P; confirmar precisão com docente).
- [ ] Se a reserva não terminar até ao deadline, enviar **SIGTERM** às VMs que ainda executam.
- [ ] Decorridos **2 segundos**, enviar **SIGKILL** às VMs que persistirem.
- [ ] Depois, enviar **SIGUSR1** ao PID do cliente que fez a reserva (se ainda existir sessão/processo).
- [ ] CONNECT passa a incluir o PID do cliente (o enunciado não indica **posição nem tipo binário** desse campo).
- [ ] Após SIGUSR1, cliente imprime mensagem de erro em `stderr` e desconecta-se, sem chamar funções não seguras diretamente num handler POSIX.
- [ ] O timeout é por **reserva**, e pode haver vários em simultâneo; não usar um único `alarm(T)` reiniciado a cada reserva sem coordenação.
- [ ] Se a sessão terminou voluntariamente enquanto a VM executava, a VM mantém-se sob gestão e continua sujeita a timeout; não enviar sinais a PID de cliente já desligado.

## 5. Protocolo do Exercício 1 — o que o PDF diz realmente (p. 5–6)

Os formatos são concatenações de **campos binários**, sem delimitadores e sem padding entre campos (P: implementar leitura/escrita campo a campo). Strings são arrays fixos preenchidos com zeros. Tamanhos de `size_t`, `unsigned int` e `double` são os da ABI de C na mesma máquina; **não** escrever estruturas C inteiras com ponteiros ou padding. É um protocolo de FIFO local, não há endianness de rede no enunciado.

| OP | Pedido | Resposta |
|---|---|---|
| `1 CONNECT` | `char(1) + char req[40] + char resp[40] + unsigned int client_id` | `char result + size_t num_servers + size_t ram + size_t disk + double cpus` |
| `2 DISCONNECT` | `char(2)` | **nenhuma** |
| `3 DEFINE` | `char(3) + char id[40] + char input_folder[1024] + char exec_path[1024] + size_t ram + size_t disk + double cpu` | `char result` |
| `4 RESERVE` | `char(4) + char reservation_id[40] + size_t items_count +` N vezes `(char vm_type_id[40] + size_t amount + size_t server_id)` | `char result` |
| `5 RUN` | `char(5) + char reservation_id[40]` | `char result` |
| `6 LIST` | `char(6)` | `char result + size_t num_vms +` N vezes `(char vm_id[44] + char vm_type_id[40] + int client_id + size_t server_id + char vm_state)` |

**Tamanho CONNECT da etapa 1:** `1+40+40+sizeof(unsigned int)` = **85 bytes em Linux típico**, inferior a `PIPE_BUF`; várias escritas pequenas no FIFO partilhado **não** garantem atomicidade da mensagem. Montar CONNECT num buffer contíguo e enviá-lo em **uma única chamada `write`** <= `PIPE_BUF`, tratando interrupção/erro sem enviar fragmentos concorrentes.

**Dúvida textual comprovada:** a tabela escreve `DISCONNECT: <Sem Resposta>`, mas a nota explicativa na mesma página dá um exemplo de resposta de `disconnect` com dois bytes. Escolha provisória: obedecer à **tabela e secção descritiva da operação** (sem resposta); confirmar com professor.

**Extensões necessárias ao Exercício 2:** o PDF não atualiza a tabela para mostrar o PID em CONNECT nem o TIMEOUT em RESERVE; o contrato `03` fixa uma proposta inequívoca **sujeita a validação**. Não apresentar essa escolha como formato imposto pelo professor.

## 6. Problemas concretos do código base a tratar antes de confiar em concorrência

| Risco verificado (B) | Localização | Impacto / ação atribuída |
|---|---|---|
| `reservation_validate` retorna num ramo sem desbloquear `dc->lock` | `datacenter_utils.c:66-69` | Deadlock persistente após reserva inválida; **B corrigir**. |
| `reservation_try_apply` devolve `1` quando já existe ID, e `datacenter_reserve` interpreta `1` como «esperar e tentar de novo» | `datacenter_utils.c:181-185` + `datacenter.c:397-413` | Espera infinita numa colisão de IDs; **B diferenciar erro definitivo de falta temporária de recursos**. |
| Verificação `saved_num_hosted_vms + amount >= MAX_HOSTED_VMS` | `datacenter_utils.c:204` | Impede ocupar exatamente o último slot; **B corrigir lógica de capacidade**. |
| `reservation_apply` pode falhar em `calloc`, não limpa alocações anteriores e retorno não é verificado | `datacenter_utils.c:128-136,220-222` | Reserva parcial, fuga de memória e resposta falsa de sucesso; **B implementar atomicidade/rollback**. |
| `VM.client_id` nunca preenchido | `datacenter_utils.c:145-163` | LIST com cliente incorreto; **B preencher no momento da alocação**. |
| `vm_destroy` pode fazer `reservation_destroy` (que compacta array) durante o percurso de reservas | `datacenter_utils.c:253-340` | Risco de ponteiros/índices inválidos e acesso a reserva deslocada; **B rever passagem e compacção sob mutex**. |
| `datacenter_execute` marca `running_vms=num_vms` antes dos forks; `spawn_all_vms` pode falhar a meio | `datacenter.c:428-435`, `datacenter_utils.c:456-479` | Reserva parcialmente lançada, contador incorreto; **B definir rollback/estado parcial consistente**. |
| Reaper faz `waitpid(-1,...)` e no shutdown itera reservas, que podem mudar | `datacenter.c:35-74,101-115` | Races durante cleanup/esperas; **B manter reaper único e coordenar destruição**. |
| `read_all`/`write_all` não repetem automaticamente após `EINTR`; `write` em FIFO sem leitor pode levantar SIGPIPE | `common/filesystem.c:50-81` | Clientes/servidor terminam ou interpretam sinal como falha permanente; **A adaptar rotinas** e ignorar/tratar SIGPIPE. |
| FIFO de sessão aberto com `O_RDWR` pelo servidor impediria observar EOF do cliente | Não existe ainda | **A não usar `O_RDWR` como solução simplista de abertura**; abrir pontas de leitura/escrita conforme contrato. |
| O servidor só imprime LIST em stdout | `datacenter.c:442-542` | Cliente não recebe registos; **B construir snapshot e A enviar resposta wire**. |
| IDs de reserva iguais em clientes diferentes não têm namespace, e diretórios são `/tmp/CloudIST/<reserva>` | `datacenter_utils.c:23-39,352-385` | Possível colisão entre sessões; **B usar `(client_id,id)` e diretórios separados, a confirmar**. |
| Cliente imprime `show list` após sucesso | `client/api.c:128-134` | Saída extra indevida; **A remover e usar `print_vm`**. |
| `client/parser.c` contém `printf("1"..."4")` de debug em erros | `client/parser.c:349-376` | Ruído na saída; **A remover**. |
| `client/parser.h` declara funções não implementadas | `client/parser.h:112-123` | Potenciais erros futuros se utilizadas; **A eliminar protótipos mortos ou implementar apenas se necessário**. |
| `common.h` usa `pthread_mutex_t` sem `#include <pthread.h>` explícito | `common/common.h:46` | Header não autónomo; **B acrescentar inclusão**. |
| Makefile do servidor referencia `../common/filesystem.o`, mas compila um `filesystem.o` local pela regra genérica | `cloudIst/Makefile` | Build incremental frágil; **A tornar regra explícita e local**, sem trocar flags com build do cliente. |
| Cliente `client_id` é conversão de `size_t` para `unsigned int` sem verificar limite | `client/client.c:41-47` | Truncagem possível; **A validar**. |
| `cpulimit` executa via `execlp` e pode ser processo *wrapper* | `datacenter_utils.c:443-450` | Sinal enviado só ao PID wrapper pode deixar workload vivo; **B testar grupos de processos**. |

> **Nota de proporcionalidade:** não é preciso reescrever todo o DataCenter. Corrigir os caminhos acionados por múltiplos clientes e pela destruição assíncrona de VMs, mantendo `dc->lock` como proteção simples do estado comum, é suficiente e mais fácil de defender.

## 7. Dependências, sincronização e ownership

1. `client/parser` preenche `VMType` / `Reservation` -> `client/api` serializa -> `sessions` descodifica -> `datacenter_*` (B) valida/muta -> `sessions` serializa resultado -> `client/api` imprime/retorna.
2. `common/common.h` define formatos em memória, **não** define layout wire. `common/protocol.h` partilha os códigos e um registo simples de LIST; strings e números sempre escritos campo a campo.
3. `DataCenter.lock` protege `vm_types`, `reservations`, `servers`, `VM*`, metadados de timeout e estado de execução. Proposta: só **B** mantém a invariantes destas estruturas. **A** chama apenas as funções públicas acordadas.
4. A fila de CONNECT tem mutex/condições independentes do `DataCenter.lock`. **Nunca manter simultaneamente um mutex de fila e `dc->lock` enquanto se faz I/O bloqueante**.
5. Cada worker é dono dos descritores do cliente e da estrutura `ClientSession`; a anfitriã é dona do FIFO de registo; o cliente cria/remove os seus FIFOs; o servidor cria/remove o FIFO de registo.
6. Os VMs são alocados com `calloc` no domínio e vivem até limpeza pelo reaper ou cancelamento de reserva pendente, não até ao fim de uma sessão.
7. `dc_snapshot_vms` devolve cópia isolada: A pode fazer `write` potencialmente bloqueante **depois** de B libertar `dc->lock`.
8. A thread do temporizador não pode dormir 2 segundos com mutex do DataCenter bloqueado nem depender de o worker continuar conectado. **`term_sent_at` tem de guardar o instante real de SIGTERM**, para medir os 2 s posteriores, e notificar no máximo uma vez.
9. **Cancelamento da espera por recursos:** a tentativa `datacenter_reserve_for_client` de B devolve `OK/ERROR/RETRY` sem aguardar; em `RETRY` o worker A usa `poll(POLLHUP)` no FIFO request em intervalos de cerca de 200 ms. Um EOF/hangup termina a sessão e liberta o worker; não há necessidade de B consultar FDs nem de depender só de `kill(pid,0)`.
10. **Monitorização simplificada:** uma thread B varre deadlines via `CLOCK_MONOTONIC`; SIGALRM/setitimer/self-pipe deixa de ser padrão. A expressão «signal handler» do enunciado pode requerer handler no servidor; assinalar dúvida docente, não afirmar equivalência.
11. **Notificação e disconnect:** `owner_connected` e `timeout_notification_sent` ficam sob o mesmo `dc->lock`, com envio de `SIGUSR1` serializado perante `disconnect_client`; grupos de processos das VMs têm de ser seguidos mesmo se `cpulimit` morrer primeiro.

## 8. Alternativas de divisão avaliadas

| Alternativa | Vantagem | Problema | Veredito |
|---|---|---|---|
| Um estudante Exercício 1, outro Exercício 2 | Fácil de explicar | Exercício 2 depende quase totalmente do 1 e ambos modificam `client.c`, `common.h`, `datacenter.*`; desenvolvimento serial | **Rejeitada** |
| Um estudante cliente, outro servidor | Quase sem conflito de ficheiros | Servidor concentra anfitriã, workers, reservas, LIST e timeouts; carga muito desigual | **Rejeitada** |
| Dividir ficheiros centrais `datacenter.c`/`api.c` pelos dois | Paralelismo aparente | Conflitos e responsabilidades de locking pouco claras | **Rejeitada** |
| **A = comunicação+sessões; B = domínio+timeout** | A faz cliente e anfitriã/workers; B isola estado partilhado e temporização; contratos testáveis independentemente | Necessário congelar assinaturas muito cedo e preparar testes com stub | **Escolhida** |

Carga qualitativa esperada: A ≈ 50–55%, B ≈ 45–50% (estimativa, não medida). A constrói mais lógica de protocolo; B assume as decisões de concorrência mais sensíveis.

## 9. Decisões pendentes a confirmar com docente (prioridade)

1. **ALTA — `TIMEOUT` na sintaxe de `R`:** posição entre ID, itens ou no fim? PDF só diz «parâmetro adicional»; plano propõe `R <ID> <TIMEOUT> (<TIPO> <QTD> <SERVIDOR>)+`.
2. **ALTA — extensão do formato binário:** posição e tipo do PID de CONNECT e do TIMEOUT de RESERVE. Ver contrato; tabela impressa cobre só Exercício 1.
3. **ALTA — termo «signal handler» do Exercício 2:** é obrigatório um handler assíncrono no servidor (`sigaction`/SIGALRM), ou aceita-se uma thread POSIX com relógio monotónico que envia sinais, tendo o cliente um handler para SIGUSR1? **Plano-base simplificado:** monitor em thread única; se professor exigir handler servidor, acrescentar o mínimo necessário. Não declarar a solução sem handler automaticamente conforme.
4. **MÉDIA — IDs de reserva:** mesmo identificador em dois clientes distintos deve ser aceite? Contrato favorece namespace por `client_id`, sem alterar IDs que o cliente vê.
5. **MÉDIA — `DISCONNECT` com resposta:** tabela diz sem resposta, nota em p. 5 contradiz.
6. **MÉDIA — `TIMEOUT=0`:** expiração imediata ou pedido inválido?
7. **MÉDIA — relógio e instante de início:** contar a partir do sucesso de `A`/início dos forks, não de `R`?
8. **MÉDIA — `LIST` de VMs terminadas:** o enunciado especifica VMs **alocadas** (não necessariamente histórico de terminadas); baseline remove-as após reaping. Preservar essa interpretação.
9. **MÉDIA — teste num laboratório onde `cpulimit -q` esteja instalado/aceite:** a base inclui esta opção.

**Regra:** dúvidas sobre ABI e sintaxe devem ser resolvidas **antes** de trabalho independente; dúvidas de apresentação de output podem ser confirmadas até à integração.

## 9.1 Decisões novas da revisão direcionada

**Mantém-se a divisão original:** A é dono do cliente, FIFOs, anfitriã e workers; B é dono do DataCenter, reservas, reaper e monitor de timeouts. Não foram inventadas funções já existentes: `datacenter_reserve_for_client` e status `DC_RESERVE_*` continuam propostas a implementar.

**Cinco alterações práticas:**

1. **Wire E2 marcado [D]:** PID no fim de CONNECT, TIMEOUT no fim de RESERVE e sintaxe `R ID TIMEOUT ...` são escolhas coerentes, **mas o PDF não fixa as posições**. Confirmar com o docente antes de assegurar compatibilidade com testes.
2. **R cancelável sem bloquear B:** cada tentativa de alocação retorna imediatamente `OK`, `ERROR` ou `RETRY`; A faz a espera externa com `poll(POLLHUP)` no FIFO. B mantém atomicidade e ownership da reserva.
3. **Timeout minimalista:** monitor único e `CLOCK_MONOTONIC`; `term_sent_at` guarda hora do envio efetivo de SIGTERM; signal handler no servidor fica [D] até confirmação do professor.
4. **Integração antecipada:** prazo interno **28/11/2026** para CONNECT, DEFINE e LIST reais; R/A e timeouts não bloqueiam este teste.
5. **Disconnect + processos descendentes:** o lock de B ordena a decisão de notificar face a disconnect observado; PGID continua rastreável depois de o wrapper `cpulimit` sair, evitando workloads órfãos.

## 10. Critério de aceitação global

Concluído só quando: (a) `make` e `make clean` em servidor/cliente sem warnings; (b) testes da etapa 1.1 e 1.2 passam com `max_clients=1` e `>1`; (c) nenhuma sessão ou FIFO pendente sobrevive indevidamente; (d) `SIGTERM` / `SIGKILL` / `SIGUSR1` cumprem os instantes; (e) reaper limpa recursos e não deixa workloads órfãos; (f) o ZIP final só contém fonte/headers/Makefile e a declaração de honra PDF é preparada separadamente; (g) ambos explicam cada nova função e invariantes da implementação.
