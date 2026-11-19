# CloudIST — Parte 2 | 02. Plano autónomo — Pessoa B (`suranyi-branch`)

**Versão:** v1.0 FINAL (correção pontual monitor/reaper; divisão A/B e arquitetura preservadas).

**Missão:** transformar o DataCenter da base oficial num **domínio partilhado seguro por múltiplos clientes** e implementar **cancelamento de reservas, execução concorrente e TIMEOUT por reserva**. **Responsável:** B. **Não alterar `client/`, `cloudIst/main.c`, `cloudIst/sessions.c/.h` nem os Makefiles sem acordo**. Ler `00_ANALISE_TECNICA.md` e `03_INTEGRATION_CONTRACT.md` antes de desenvolver.

## 1. Requisitos sob tua responsabilidade

- Exercício 1: recursos partilhados, tipos de VM globais, reserva identificada por sessão/cliente, no máximo uma reserva bem-sucedida por sessão (A faz primeira barreira, B valida propriedade), lançamento de VMs, listagem de **todas** as VMs alocadas com owner, cancelamento de reserva PENDING após disconnect/EOF, preservação de RUNNING, libertação correta após reaper.
- Exercício 2: guardar `timeout_seconds`, PID do cliente e tempo de início; verificar múltiplas reservas com deadlines simultâneos; enviar SIGTERM às VMs no deadline, SIGKILL 2 segundos depois se necessário, SIGUSR1 ao cliente ainda conectado; coordenar com reaper e tratar `cpulimit` como possível processo-wrapper.
- Robustez: corrigir problemas reais da base que podem originar deadlocks, espera infinita, oversubscription, libertação dupla, reservas incompletas e falhas após `fork`.

## 2. Ficheiros e funções existentes relevantes

| Ficheiro teu | Funções atuais [B] | Trabalho necessário |
|---|---|---|
| `cloudIst/datacenter.c` | `datacenter_init`, `datacenter_destroy`, `datacenter_run`, `datacenter_define_VM`, `datacenter_reserve`, `datacenter_execute`, `datacenter_list`, `datacenter_vm_wait_thread` | Configurar sem `.conf`; guardar ownership; novas interfaces para A; coordenação do reaper com timer |
| `cloudIst/datacenter.h` | `DataCenter` e protótipos | Acrescentar **exatamente** as assinaturas acordadas na Secção 5 do contrato |
| `cloudIst/datacenter_utils.c` | `reservation_validate`, `reservation_try_apply`, `reservation_apply` (static), `VMType_exists`, `reservation_exists` (static), `find_pending_reservation`, `vm_destroy`, `reservation_destroy`, `vm_prepare_directory`, `spawn_vm_child`, `spawn_all_vms`, `wait_for_all_vms` | Validação+rollback, namespace de cliente, cleanup das PENDING, grupos de processos, invariantes no fim das VMs |
| `cloudIst/datacenter_utils.h` | Protótipos internos de domínio | Ajustar interfaces internas sem depender de A |
| `cloudIst/resources.c/.h` | `resources_can_fit`, `add`, `sub`... | Reutilizar; corrigir só se necessário e testado |
| `common/common.h` | `VM.client_id` e `Reservation` sem dono nem timeout | Inserir campos do contrato, `#include <pthread.h>` e `<time.h>`; manter nome/tamanhos exatos |
| `cloudIst/parser.c/.h` | Código do servidor para `.conf` antigo | Não é parser dos FIFOs; só remover/rever funções legadas se necessário à configuração nova, coordenando com A que usa parsing de CLI |

**Não criar um `server` paralelo ou segunda cópia do DataCenter.** Reutilizar a base, mexendo apenas no necessário. A espera que as funções públicas tenham nomes e assinaturas exatos do contrato.

## 3. Dependências concretas da Pessoa A

A fornece pedidos já descodificados como `VMType` e `Reservation`, com `client_id` e `client_pid` confiáveis do CONNECT, e chama as funções de negócio de B; B nunca lê/escreve FIFOs nem trata os opcodes. A também mantém a flag por sessão `has_reserved` e transforma `VMListEntry[]` numa resposta LIST.

**Como trabalhar sem A:** criar um pequeno `test_datacenter.c` **privado e não incluído na entrega** que chama diretamente `datacenter_init`, `datacenter_configure`, `datacenter_define_VM`, `datacenter_reserve_for_client`, `datacenter_execute_for_client`, `datacenter_snapshot_vms`, `datacenter_disconnect_client` e `datacenter_destroy`. Usar executáveis de VM simples controlados para testes (saem logo, `sleep`, ignoram SIGTERM), não depender de FIFOs ou cliente.

## 4. Invariantes obrigatórias do domínio (explicá-las na oral)

**I1.** Para cada servidor, a disponibilidade resulta do total menos os recursos de **todas as VMs ainda alocadas**; uma VM nunca é debitada duas vezes ou libertada duas vezes.

**I2.** Todo `VM*` em `Reservation.vms[]`/`Server.hosted_vms[]` aponta para VM viva e aparece nos dois lugares; ao destruir VM remove ambas as referências e liberta a memória uma única vez.

**I3.** A chave de reserva é **proposta** `(owner_client_id, reservation_id)`; encontrar/executar só se pertencer ao cliente. Dois clientes podem usar a mesma string de ID sem se confundirem; confirmar professor se a unicidade é global.

**I4.** Os VMTypes estão no DataCenter global e **sobrevivem a disconnects**. Os ponteiros para `vm_types[]` podem persistir enquanto o array for estável (o código só faz append), e ficam sob `dc->lock` nas mutações.

**I5.** Uma reserva PENDING é cancelável em disconnect; uma RUNNING continua com VMs até elas acabarem (espontaneamente ou via TIMEOUT), mesmo depois de não existir sessão.

**I6.** Um cliente que envia `A` para reserva de outro recebe erro; `R` não atribui VMs extra em caso de erro; LIST revela todas as VMs alocadas, independentemente do dono.

**I7.** `running_vms` corresponde às VMs lançadas/ainda vivas segundo estado do reaper. Nunca incrementar para `num_vms` sem resolver de maneira consistente um `fork` que falha a meio.

**I8.** `timeout_stage` só evolui `0 -> 1 -> 2 -> 3` ou termina com libertação da reserva. **Quando `stage>=2`, a reserva permanece válida até `timeout_notification_resolved=1`, mesmo com `running_vms=0`.** Sem expiração e com todos os grupos terminados, pode ser removida sem notificação.

**I9.** Sob mutex de domínio, compacção de `dc->reservations[]` não deixa a reaper/monitor/worker a usar ponteiros antigos. Uma `Reservation*` não é retida após desbloquear quando pode haver `memmove`.

**I10.** Nenhuma thread chama `waitpid` sobre as mesmas VMs em paralelo: reaper único; monitor só sinaliza, não recolhe. **Ambos acedem às reservas sob `DataCenter.lock` e usam a mesma condição privada de finalização**, sem ponteiros sobreviventes à compactação.

## 5. Milestones e ordem recomendada

### B0 — Contrato e preparação (19–21 nov; conjunto)

1. Verificar em `common/common.h` os tamanhos reais e acrescentar campos do `03_INTEGRATION_CONTRACT.md` ao fim de `Reservation`: `timeout_seconds`, `owner_client_id`, `owner_pid`, `start_time`, **`term_sent_at`**, `timeout_stage`, **`timeout_notification_sent`**, **`timeout_notification_resolved`**, `owner_connected`. Acrescentar includes `<pthread.h>` e `<time.h>`.
2. Colaborar com A em `common/protocol.h`, verificar `VMListEntry`, **`DC_RESERVE_OK/ERROR/RETRY`** e assinaturas de `datacenter.h`; A mantém ownership dos Makefiles e do cliente. Dúvidas [D] do Exercício 2 enviadas ao professor, sem inventar compatibilidade com autograder.
3. Fazer o commit inicial de contrato na `main` **sem implementação**, e atualizar ambas as branches.

**Aceite se:** o código base ainda compila com as novas definições e ambos usam o mesmo ABI interno.

### B1 — Configurar DataCenter e corrigir bugs fundamentais (21–24 nov)

**Implementar função nova:**

```c
int datacenter_configure(DataCenter *dc, size_t num_servers,
                         const Resources *per_server, size_t local_cores);
int datacenter_get_specs(DataCenter *dc, size_t *num_servers,
                         Resources *per_server);
```

- `configure` faz a inicialização física que hoje ocorre em `datacenter_run` (`datacenter.c:330-359`), mas **sem** ler diretório `.conf` nem criar threads de parsing. **Preservar** `datacenter_init` (mutex e reaper), `destroy`, e a API de `define_VM` da Parte 1.
- `get_specs` devolve número de servidores e capacidades de um servidor (são iguais na CLI). Retornar erro em estado não configurado.
- Definir regra de inicialização/erro: em caso de alocação parcial, `destroy` pode ser chamado com segurança; inicializar todos os campos de `DataCenter` antes das threads que os usam (`local_cores`, num_servers, etc.).
- Corrigir `reservation_validate` (`datacenter_utils.c:66-69` **falta unlock**) antes de executar vários workers. Validar servidor ID antes de calcular/use `server_idx=item->server_id-1` e antes de indexar array.
- Corrigir `reservation_try_apply`: colisão/ID duplicado deve ser **erro definitivo** e não reintento infinito; `>=MAX_HOSTED_VMS` impede ocupar exatamente a última vaga; contabilizar vários pares no mesmo servidor.
- Verificar todos os `malloc`/`calloc`; não guardar reserva se `reservation_apply` falhou; em falha libertar VMs temporárias sem corromper `available` e hosted arrays.

**Testes independentes:** inicialização N servidores, `num_servers=0`, `local_cores=0`, recurso inválido, DEFINE válido e repetido, tipo inexistente, ID servidor 0/N+1, montante 0/limite, último slot 128, duplicado (não espera indefinidamente), falha de alocação simulada com harness quando viável.

**Aceite se:** sem deadlock com entradas inválidas e sem alteração de recursos após operação falhada. Valgrind/ASan opcional nesta fase.

### B2 — Reservas pertencentes a clientes e cleanup (24–28 nov)

**Implementar/adaptar:**

```c
int datacenter_reserve_for_client(DataCenter *dc, Reservation *request,
                                  unsigned int client_id, pid_t client_pid);
void datacenter_disconnect_client(DataCenter *dc, unsigned int client_id);
```

- Validar pedido, campos permitidos, `items_count`, limites globais, capacidade; copiar **apenas** valores wire do `request` e calcular ponteiros `vm_type` no servidor.
- Preencher `owner_client_id`, `owner_pid`, `owner_connected=1`, `timeout_seconds`. Preencher `VM.client_id` na alocação. Ficam protegidos por `dc->lock`.
- Usar chave `(client_id,reservation_id)` se docente aceitar; alterar os helpers `reservation_exists`/`find_pending_reservation` para receber ID do dono ou oferecer variantes privadas. **Nunca executar reserva de outro cliente**.
- O servidor pode manter no máximo 256 reservas e 128 VM por reserva, sem ultrapassar `MAX_HOSTED_VMS` em cada servidor. Usar recursos reais disponíveis ao aplicar, e recurso total ao validar viabilidade.
- `disconnect_client` cancela reservas PENDING e devolve cada recurso reservado, removendo VM de `Server.hosted_vms`, limpando `Reservation.vms`, libertando VM e compactando `dc->reservations[]`. **Não** apaga VMTypes. Em reserva RUNNING, marca `owner_connected=0` e deixa VMs executarem e serem monitorizadas. **Se uma reserva já expirou, continua retida mesmo que o reaper tenha recolhido todas as VMs, até o monitor marcar a notificação como resolvida (dispensada por disconnect).**
- Não chamar `vm_destroy` com PID zero para remover uma VM pendente: implementar helper próprio de desalocação ou partilhar um helper privado que remova **ambas** as referências e devolva recursos.
- Se o namespace de reservas for por cliente, diretórios devem também distinguir dono, p.ex. `/tmp/CloudIST/<client_id>/<reservation_id>/<vm_id>` (detalhe **proposto**, não pedido textualmente); preservar `VM.id` visível e limites de 44 chars. Verificar colisões sem alterar path de input da VM indevidamente.
- **Alteração obrigatória (cancelamento de R):** `datacenter_reserve_for_client` faz **uma única tentativa atómica** e retorna `DC_RESERVE_OK=0`, `DC_RESERVE_ERROR=1` ou `DC_RESERVE_RETRY=2`. Não contém `while(1)`, `sleep`, `nanosleep`, `poll` ou espera por recursos. Só `RETRY` é usado para insuficiência **temporária** de recursos/limites; validação estrutural impossível, IDs duplicados, alocação falhada e outros erros definitivos dão `ERROR`. Em `RETRY` o estado do domínio é exatamente igual ao anterior. A espera (200 ms via `poll` no FIFO request) e a deteção de `POLLHUP` pertencem **exclusivamente a A**; B não recebe nem manipula FDs. Esta é a solução acordada para não prender um worker após o cliente morrer.
- Quando A chama `datacenter_disconnect_client`, marcar imediatamente `owner_connected=0` **sob `DataCenter.lock`** e só depois limpar PENDING; a decisão de SIGUSR1 do monitor usa o mesmo lock. Nunca fazer a sequência insegura «verifica flag; unlock; kill PID». Em caso de morte abrupta ainda existe limitação inerente à possível reutilização de PID.

**Testes independentes:** R válido sem recursos devolve `RETRY` sem bloquear (medir tempo da chamada e comparar snapshots); R inválido/ID duplicado devolve `ERROR`, não `RETRY`; `RETRY` seguido de libertação de recursos passa a `OK`; dois clientes com tipos partilhados; R de tipo criado pelo outro; R1 do cliente 10 e R1 do cliente 11; disconnect antes de RUN liberta imediatamente; disconnect depois de RUN não mata filhos; IDs de VM e diretórios não colidem; reserva inválida não modifica estado; LIST com owner certo.

**Aceite se:** nenhuma chamada de reserva prende o worker; toda a decisão de alocar/esperar é atómica e tem um retorno definitivo `OK/ERROR/RETRY`; nenhum recurso fica reservado por cliente desligado antes de executar e nenhuma VM em execução morre apenas porque a sessão terminou.

### B3 — RUN/reaper/listagem consistente (**snapshot mínimo até 28 nov**; RUN/reaper até 1 dez)

**Implementar:**

```c
int datacenter_execute_for_client(DataCenter *dc,
                                  const char *reservation_id,
                                  unsigned int client_id);
int datacenter_snapshot_vms(DataCenter *dc, VMListEntry **entries,
                            size_t *count);
```

- Partir do `datacenter_execute` da base (`datacenter.c:419-439`) para acrescentar verificação do dono; se a reserva é alheia, terminada ou já iniciada, retornar 1 sem efeito.
- Resolver falha **parcial** de `spawn_all_vms`: se falhou depois de alguns forks, não manter VMs «RUNNING» com contador inventado nem deixar reservas em estado PENDING sem filhos válidos. Definir claramente: rollback/terminação dos processos já lançados e recolha posterior pelo reaper, ou outro caminho transacional que preserves invariantes.
- Evitar `fork()` em contexto multithread que executa código não async-signal-safe no filho antes de `exec` (`spawn_vm_child` da base faz `snprintf`, `absolute_path` e `fprintf`). Preparar paths/strings no parent e deixar no child sobretudo `setpgid`, `setrlimit`, `chdir`, `dup2`, `exec`, `_exit` — ou documentar opção segura equivalente.
- Assegurar que `vm->pid` e `VM_STATE_RUNNING` são registados antes de o reaper tratar a saída do processo (ou enquanto ainda protegido pelo lock). Coordenar `running_vms` e compactação; evitar que reaper e worker usem ponteiro depois de `memmove`.
- **Entregar a A `datacenter_snapshot_vms` operacional até 28/11** (mesmo que ainda não haja VMs, LIST deve devolver `result=0`, `num_vms=0` corretamente). Isto permite o primeiro vertical slice CONNECT/DEFINE/LIST dentro do prazo.
- `datacenter_snapshot_vms`: sob `dc->lock`, contar VMs alocadas em `servers[].hosted_vms`, alocar array de `VMListEntry`, preencher `[44],[40],int,size_t,char`, libertar lock, devolver cópia; A escreve por FIFO e liberta `free` depois. Não passar arrays internos ao worker.
- LIST deve incluir RESERVED + RUNNING, não apenas VMs do cliente, e sem imprimir tabela do `datacenter_list()` no servidor como substituição de resposta. Pode manter impressão antiga como helper diagnóstico, mas não como fonte da API.
- Reaper `datacenter_vm_wait_thread` é o **único coletor**. Em término, marcar filhos recolhidos, atualizar contadores e devolver recursos **uma única vez quando já não há processos do grupo a executar**; não tocar em `ClientSession` nem FDs. **Exceção indispensável:** se `timeout_stage >= TERM_SENT` e `timeout_notification_resolved=0`, **não destruir nem compactar a reserva**, mesmo que a última VM termine. Reaper e monitor usam o mesmo lock e helper privado de finalização, que verifica também a ausência de grupos vivos.

**Testes independentes:** RUN de reserva alheia -> erro; RUN duas vezes -> erro; LIST 1 reservada/2 running; `sleep 1` + terminada -> lista diminui e recursos voltam; exit instantâneo após fork; dezenas de VMs pequenas a sair concorrencialmente; reserva que liberta a última VM enquanto outra a consulta.

**Aceite se:** contabilidade consistente e nenhuma VM duplicada/fantasma em LIST. Primeiro ponto de integração real com A (E1.1/E1.2).

### B4 — TIMEOUT e sinais — Exercício 2 (29 nov – 5 dez)

**Preferir a implementação mais pequena que cumpra o enunciado.** Desenho interno proposto: **uma thread monitor de deadlines**, sem `setitimer` + `SIGALRM` + self-pipe por defeito. Monitor acorda aproximadamente a cada 100 ms, usa `CLOCK_MONOTONIC`, faz inspeção do estado sob `dc->lock` e envia os sinais adequados. **Não assumir que isto dispensa um handler no servidor:** o enunciado fala em «signal handler»; confirmar com o docente se é requerido um `sigaction` concreto. Se sim, integrar o handler mínimo necessário sem contaminar o domínio ou a fronteira A/B.

**Sequência de estados e retenção (contrato §7):**

```text
R aceite: flags timeout_notification_sent/resolved=0; sem relógio ainda.
A (RUN) aceite: start_time monotónico; stage=ARMED.
Todos os filhos e grupos terminam naturalmente antes de TERM: cleanup normal;
    nenhum SIGUSR1.
Deadline com grupo vivo: monitor envia SIGTERM e guarda term_sent_at;
    stage=TERM_SENT. A reserva NÃO pode ser destruída pelo reaper.
Reaper recolhe logo a última VM: atualiza contadores e recursos já inativos,
    mas mantém dono/PID/PGIDs/reserva porque a notificação está pendente.
Se todos os grupos terminarem após TERM: monitor resolve SIGUSR1 (ou dispensa),
    marca timeout_notification_resolved=1; só então poderá finalizar.
Se ainda houver grupo vivo em term_sent_at+2s: enviar SIGKILL ao persistente;
    stage=KILL_SENT; resolver notificação; continuar recolha/cleanup.
A reserva só é destruída quando filhos recolhidos, grupos terminados,
    recursos/refs libertos e notificação resolvida (quando houve timeout).
```

**Cuidados obrigatórios (sem novas APIs públicas):**

1. `term_sent_at` é o instante real do SIGTERM, diferente do deadline. **Nunca** emitir SIGKILL antes de `term_sent_at + 2 s`; omitir SIGKILL se nenhum grupo subsistir. O monitor não dorme com `dc->lock` tomado e suporta TIMEOUT=UINT_MAX sem overflow.
2. **Reaper e monitor sincronizam pelo mesmo `DataCenter.lock`.** O reaper é o único a chamar `waitpid`. A decisão de TERM, alteração de estágio, decisão de sinalização ao cliente e destruição de reserva ocorrem sob lock. Uma rotina **`static` privada sugerida** `reservation_try_finalize` valida a condição completa e compacta/destrói apenas uma vez; é invocável por reaper e monitor com lock tomado. Não reter `Reservation*` após unlock nem continuar loop com índice deslocado por `memmove`.
3. Após TERM, `timeout_notification_resolved=0` **impede a libertação do registo da reserva**, ainda que `running_vms==0`; devem sobreviver `owner_client_id`, `owner_pid`, `owner_connected`, `term_sent_at`, estágio e PGIDs. `timeout_notification_sent=1` só quando o syscall `kill(pid,SIGUSR1)` tem sucesso; `resolved=1` também quando a notificação é dispensada (cliente já desligado/PID inválido) ou a tentativa falha (`ESRCH`/`EPERM` registados). Não tentar sinalizar repetidamente.
4. SIGUSR1 é enviado **apenas após todos os grupos terminarem em resposta a SIGTERM**, ou **após o SIGKILL necessário ter sido emitido**. Sob lock, testar `owner_connected`, PID válido e `!timeout_notification_resolved`; executar `kill(pid,SIGUSR1)` ainda sob lock e marcar o resultado. `datacenter_disconnect_client` marca `owner_connected=0` com o mesmo lock; ganha uma ordem consistente com o monitor. Reconhecer limite de reutilização de PID em morte abrupta não detetada.
5. `cpulimit` pode ter terminado antes do workload. Guardar o PGID válido de cada grupo até não haver descendentes ativos. Não considerar a saída do wrapper equivalente a VM completamente terminada nem devolver recursos dessa VM duas vezes. Se o reaper já acabou e o grupo terminar mais tarde, o monitor também pode invocar o helper de finalização sob lock; **nunca faz `waitpid`**.
6. No shutdown, parar/juntar monitor e reaper antes de destruir memória e mutex. A eventual exigência de um *signal handler* no servidor e as convenções PID/TIMEOUT mantêm-se dúvidas **[D]**; esta correção não pretende resolvê-las.

**Corrida a reproduzir obrigatoriamente:** depois de o monitor enviar SIGTERM, a última VM termina de imediato; o reaper recolhe-a **antes da próxima inspeção do monitor**. Verificar que a reserva continua acessível para SIGUSR1, que o cliente recebe **exatamente um** sinal se estiver conectado, que nenhum sinal é enviado se tiver desconectado, e que no fim desaparecem reserva, VMs e recursos sem leaks ou double-free. Usar um *harness* privado com barreira de teste para forçar a ordem, se os testes repetidos não forem determinísticos; não levar a instrumentação de teste para a entrega.

**Testes independentes:** execução curta sem TIMEOUT; `sleep 10` timeout 1 (SIGTERM), workload que ignora SIGTERM (SIGKILL não antes de 2 s **depois do SIGTERM efetivo**), filho do `cpulimit` que continua após wrapper morrer, duas reservas com deadlines distintos, disconnect antes do prazo (sem SIGUSR1), saída natural no limite, nenhuma notificação duplicada; **corrida TERM → reaper recolhe último filho → monitor notifica**, também com disconnect entre reaper e monitor; 50–100 repetições e inspeção de memória/recursos.

**Aceite se:** reaper não remove a reserva expirada antes da notificação ser resolvida; monitor/reaper não bloqueiam mutuamente; `term_sent_at` fundamenta os 2 s; workload e descendentes de `cpulimit` são terminados; no máximo um SIGUSR1 quando apropriado; reserva, recursos e PGIDs são libertados exatamente uma vez.

### B5 — Robustez, integração e preparação oral (5–10 dez)

- Reexecutar matriz do documento `04_INTEGRACAO_TESTES.md` com A; rever `dc->lock`, `Reservation*`, contadores, resets de timer e limpeza de diretórios.
- Valgrind/ASan/UBSan com processos controlados. Observar que leak reports de subprocessos podem confundir testes; isolar pai e filho.
- Rever `datacenter_destroy`: `waitpid` no reaper e `pthread_join` não podem ficar bloqueados infinitamente por um processo sem timeout; o servidor não deve destruir mutex antes das threads terminarem.
- Testar escassez temporária de recursos seguida de libertação; várias reservas com IDs iguais de clientes diferentes; morte abrupta do cliente; tempo limite e SIGKILL.
- Pedir a A para integrar em `cloudIst/Makefile` qualquer novo `.c` se criares módulo extra; não modificar esse Makefile no teu branch.
- Preparar explicação sobre ownership e cardinalidade de reservas, mutex do DataCenter, referências `VM*`, reaper, árvore de processos `fork -> cpulimit -> workload`, sinais e timers.

## 6. Matriz de testes B + critérios de conclusão

| Risco que tens de provar que não existe | Teste de aceitação |
|---|---|
| Mutex esquecido em falha | reserva inválida seguida de DEFINE/LIST noutra thread não fica pendurada |
| Falta de recursos contabilizados | snapshots antes/depois mostram `available` restaurado, sem overflow |
| Mesmo ID de reserva por clientes diferentes | namespace conforme contrato, RUN resolve apenas o dono |
| Aplicação parcialmente falhada | sem VM/recursos fantasma; retorno 1 |
| Última vaga no servidor | pode usar capacidade exata de `MAX_HOSTED_VMS`, sem excesso |
| Disconnect com PENDING | VMs canceladas e todas as capacidades restauradas |
| Disconnect com RUNNING | trabalho continua e limpa quando termina |
| Reaper vs LIST simultâneo | snapshot coerente, sem UAF / segfault |
| Reaper vs TIMER simultâneo | TERM → VM morre → reaper recolhe antes de SIGUSR1: reserva retida até notificação resolvida; estado/recursos limpos uma vez, sem UAF |
| SIGTERM | workloads que respeitam sinal terminam sem KILL desnecessário |
| SIGKILL + 2 s | grace contado desde `term_sent_at`, não desde o deadline; workloads resistentes e filhos do `cpulimit` são eliminados |
| SIGUSR1 | notificação certa, uma vez, verificação e kill serializados com disconnect no mesmo lock |
| Shutdown/error | FDs, mutexes, memória e threads sem fuga / double-free |

**Definition of Done de B:** funções públicas prometidas estão compiladas e com testes independentes; invariantes I1–I10 mantidas; domínio não conhece opcodes nem FDs; timeout/limpeza funcionam com reaper; não alterou ficheiros A sem acordo. O código de testes auxiliares de desenvolvimento não entra no ZIP.

**Teste crítico B4:** ver §5.4 de `04_INTEGRACAO_TESTES.md` para a corrida forçada TERM/reaper/monitor e variante disconnect; este teste é requisito de conclusão da milestone B4.

## 7. Perguntas prováveis na oral

1. Porque `DataCenter.lock` global e não um mutex por servidor? Que operações ficam serializadas?
2. Porque `R` de um cliente não deve poder executar `A` de outro? Como representar o dono?
3. Como cancelas uma reserva não iniciada sem eliminar VMTypes definidos por esse cliente?
4. O que acontece se uma VM morrer no microssegundo entre `fork()` e a gravação do PID?
5. Porque `waitpid` deve ser chamado por um único reaper e não também pelo temporizador?
6. Como corrigiste o caminho de erro que não fazia `pthread_mutex_unlock`?
7. Porque é que um `alarm()` isolado por reserva está errado com duas reservas concorrentes, e qual é a dúvida do docente sobre handler no servidor?
8. Porque medes deadlines com `CLOCK_MONOTONIC`?
9. Porque é que `kill(vm->pid,SIGTERM)` pode não chegar ao executável verdadeiro quando usas `cpulimit`?
10. Porque decidimos começar por uma thread monitor em vez de `SIGALRM`+`setitimer`+self-pipe? E se o docente exigir handler no servidor?
11. Porque a lista deve ser um snapshot e não um ponteiro para o array do DataCenter?
12. Como garantiste que uma falha a meio de `reservation_apply` ou de `spawn_all_vms` não deixa o sistema inconsistente?

## 8. Workflow Git simples

```bash
git switch suranyi-branch
git fetch origin
git merge origin/main                # depois do commit M0, antes de começar
# alterações apenas nos módulos sob responsabilidade B
git status
git add cloudIst/datacenter.c cloudIst/datacenter.h cloudIst/datacenter_utils.c cloudIst/datacenter_utils.h common/common.h
# adicionar só os ficheiros que modificaste, incluindo auxiliares privados se criados
git commit -m "Adapt datacenter for client-owned reservations and timeouts"
git push -u origin suranyi-branch
```

**Importante:** fazer commits separados para B1 (config/bugs), B2 (reservas/cleanup), B3 (RUN/LIST), B4 (timeout). Não publicar `test_datacenter.c` experimental na branch de entrega se não fizer parte dos testes autorizados. Coordenar as integrações e conflitos no documento `04`.
