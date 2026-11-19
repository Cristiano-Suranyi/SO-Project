# CloudIST — Parte 2 | 01. Plano autónomo — Pessoa A (`joao-branch`)

**Versão:** v1.0 FINAL — plano da Pessoa A inalterado; correção monitor/reaper é interna à Pessoa B.

**Missão:** implementar o **cliente completo** e toda a **camada de comunicação/sessões do servidor**, deixando o estado das reservas/VMs ao domínio da Pessoa B. **Responsável:** A. **Não alterar `datacenter.c` ou `datacenter_utils.c`**. Ler primeiro `00_ANALISE_TECNICA.md` e `03_INTEGRATION_CONTRACT.md`.

## 1. Requisitos sob tua responsabilidade

- Exercício 1: CLI do cliente e do servidor; FIFO de registo; FIFOs request/response; `cloudIst_connect/disconnect/define/reserve/run/list_vms`; framing binário; resposta do connect; `E`/`Q`; tratamento de EOF/morte abrupta; anfitriã, buffer produtor-consumidor, pool de exatamente `max_clients` workers, dispatch dos 6 OP_CODES; limites de clientes; impressão dos dados de LIST.
- Exercício 2: parsing de `TIMEOUT` no comando `R`, `unsigned int timeout_seconds` na mensagem RESERVE, envio de `getpid()` em CONNECT; handler **cliente** de SIGUSR1 e desconexão segura (B implementa emissão de SIGTERM/SIGKILL/SIGUSR1 no servidor).
- Infraestrutura: `Makefiles`, consolidação de `common/` e I/O robusto. Garantir compatibilidade com o DataCenter que B fornece **pelas interfaces do contrato**.

### Matriz de ficheiros — tocar / não tocar

| Tocar A | Como | Não tocar sem acordo |
|---|---|---|
| `client/api.c/.h` | Substituir todos os stubs, manter API exigida | `cloudIst/datacenter.c/.h` (B) |
| `client/parser.c/.h` | Adicionar TIMEOUT e validar parsing | `cloudIst/datacenter_utils.c/.h` (B) |
| `client/client.c` | Lifecycle, SIGUSR1, cleanup | `cloudIst/resources.c/.h` (B) |
| `client/Makefile` | Construir filesystem canónico | `common/common.h` depois de congelado (B) |
| `cloudIst/main.c` | Nova CLI e arranque de servidor | `VM`, `Reservation`, `Server`, `DataCenter` internos (B) |
| **NOVOS** `cloudIst/sessions.c/.h` | Fila, anfitriã, workers, protocolo | Alterar assinaturas do contrato unilateralmente |
| `cloudIst/Makefile` | Construir `sessions.o` e filesystem local | `cloudIst/parser.c/.h` salvo acordo |
| `common/filesystem.c/.h` | EINTR/I/O — única origem canónica | Headers locais duplicados do cliente após serem retirados |
| `common/protocol.h` (M0) | Enum e `VMListEntry` acordados | Valores OP 1–6 / layout wire |

## 2. Dependências concretas da Pessoa B

**Assinaturas previstas** em `datacenter.h` (ainda não implementadas): `datacenter_configure`, `datacenter_get_specs`, `datacenter_reserve_for_client`, `datacenter_execute_for_client`, `datacenter_snapshot_vms`, `datacenter_disconnect_client`. Reutilizar `datacenter_init/destroy/define_VM` da base (B preserva essas funções). Os tipos `Resources`, `VMType`, `Reservation`, `VMListEntry` vêm dos headers comuns.

**Não tens de esperar pela implementação de B** para testar a tua parte. Cria, **apenas no teu diretório privado de testes e fora da entrega**, um stub de DataCenter com essas assinaturas que: guarda specs fixas; responde sucesso para D/A; para R simula explicitamente **`DC_RESERVE_RETRY` duas vezes e depois `DC_RESERVE_OK`**, ou `DC_RESERVE_ERROR`; devolve 0 ou alguns registos determinísticos para LIST; contabiliza disconnects. Depois substitui o stub pela implementação real no primeiro merge de integração. Estes stubs não entram no branch principal final.

## 3. Milestones e ordem de trabalho

### A0 — Contrato + ambiente (19–21 nov; em conjunto)

**Passos:**

1. Rever e aceitar as decisões `[P]` do contrato, sobretudo sintaxe `R`, extensão wire do PID/timeout, novo retorno interno `DC_RESERVE_*` e monitorização simplificada. Registar perguntas `[D]` a enviar ao professor antes de afirmar compatibilidade com os testes.
2. Criar `common/protocol.h` e congelar assinaturas públicas. B é dono da edição de `common/common.h` com campos adicionais. A verifica se `VMListEntry` tem os campos previstos.
3. Substituir as quatro cópias em `client/` por includes/compilação de `common/` (não eliminar antes de garantir `make` do cliente). Compilar `../common/filesystem.c` em objeto **local ao cliente**; no servidor o objeto também é local.
4. `make clean && make` em ambos. No M0 não alterar semântica de reservas nem começar lógica de sessões.

**Teste:** as duas pastas compilam com todos os warnings da base; `git diff` comprova que o commit inicial contém apenas headers, contratos e build. **Aceite se:** A e B compilam contra os mesmos nomes e o commit M0 está disponível para ambas as branches.

### A1 — API serializada do cliente, sem dependência do servidor real (22–25 nov)

**Funções existentes a implementar/adaptar:**

- `cloudIst_connect(...)` (`api.c:45`): validar paths (`<=39` chars + `\0`); `mkfifo` request e response; abrir FIFO de registo; escrever CONNECT num **único** `write()` atómico; usar `getpid()` (versão final E2); abrir request/response na ordem combinada; ler `result + specs`; imprimir via `pretty_print_cloud_specs`; rollback de qualquer erro sem apagar objetos de outro processo.
- `cloudIst_disconnect(void)` (`api.c:65`): enviar byte `DISCONNECT`, sem esperar resposta; fechar ambos os FDs e `unlink` de ambos os FIFOs; devolver 0/1. Tornar rotina tolerante a cleanup parcial.
- `cloudIst_define(VMType)` (`api.c:71`): escrever **todos** os campos D na ordem/tamanho do contrato; ler 1 byte `result`; nunca enviar ponteiros. Converter caminhos locais a absolutos quando apropriado, para o servidor não interpretar caminhos relativos ao seu CWD.
- `cloudIst_reserve(Reservation)` (`api.c:78`): ID[40], items_count (size_t), cada par [40]+size_t+size_t, `timeout_seconds` no fim conforme contrato, esperar `result`; verificar `items_count <= 32` e valores de cada item.
- `cloudIst_run(char*)` (`api.c:85`): pedido `[5]+[40]` e resposta result.
- `cloudIst_list_vms(void)` (`api.c:92`): enviar `[6]`; ler `result`, `num_vms`, registos de 44/40/int/size_t/char; `print_vm(...)` por registo; não imprimir `show list` (`api.c:132`). Tratar erro/EOF parcial sem blocos eternos.
- Helpers `pretty_print_cloud_specs`, `print_vm`, `send_command`: já existem; preservar formato, apenas corrigir `send_command` e saída extra se necessário.

**Helpers novos internos** (os nomes são sugestões privadas e podem mudar sem impacto em B): `client_read_field`, `client_write_field`, `encode_fixed_string`, `cleanup_client_pipes`, estado estático `req_fd/resp_fd`, paths e `connected`. Evitar duplicar uma biblioteca de serialização complexa.

**Testes sem B:** servidor mock criado localmente que captura bytes exatos e responde payloads fixos; testar CONNECT `89` bytes (ABI x86_64 típica), D `2113`, R `53+56N`, A 41, L 1; validar `\0` em arrays e ausência de ponteiros/padding. Testar D por campo de tamanho máximo, RESERVE com 1 e 32 itens, lista vazia e com VMs, resultado 1, `close` precoce e `EPIPE`.

**Aceite se:** API deixa de imprimir stubs, devolve resultado correto e os bytes são idênticos ao contrato.

### A2 — Parser e ciclo de vida cliente (24–27 nov)

**Modificar `client/parser.c:383-425`:** acrescentar TIMEOUT em `R` na posição decidida; validar `strtoul`/`UINT_MAX` (não truncar `size_t` silenciosamente), `items_count`, delimitadores e fim da linha. Ajustar `client/parser.h`/`ParsedCommand` só se indispensável — `Reservation` passa a ter `timeout_seconds`. Atualizar texto H de `parser.c:493-515`. Remover `printf("1".."4")` de `parse_define` (linhas 352–375) e declarações mortas `print_uint`/`parse_commands` se forem desnecessárias.

**Modificar `client/client.c`:** validar range de `client_id` e comprimento dos três paths; continuar com stdin sem `.conf`, desligar no fim de `.conf`, `Q`, EOF e erro. Garantir `close(input_fd)` só se é um FD próprio: não fechar `STDIN_FILENO` inutilmente. Garantir rollback se CONNECT falhar. `E` continua `nanosleep` do lado do cliente; **nunca** enviar opcode para `E`.

**Tratamento SIGUSR1:** instalar `sigaction` no cliente antes de iniciar operações remotas. Handler **só** escreve uma mensagem fixa em `stderr` por `write` e marca `volatile sig_atomic_t`; **não chamar `cloudIst_disconnect` dentro do handler**. `run_commands` verifica flag antes/depois de comando, e após `nanosleep` interrompido. Em leituras bloqueantes da API, cuidado: se o helper genérico repetir automaticamente `EINTR`, SIGUSR1 pode deixar o cliente bloqueado. Usar **rotina cliente específica que propague a interrupção quando a flag está ativa**, ou equivalente testado; `SA_RESTART` não deve impedir a saída.

**Testes sem B:** `.conf` sem timeout (esperar erro na versão final), `.conf` com timeout, `Q`, EOF, `E 100`, `SIGUSR1` durante `E`, durante leitura FIFO bloqueante, enquanto espera stdin; confirmar mensagem em `stderr` e apenas uma limpeza. **Aceite se:** comportamento local robusto e sem operações após notificação.

### A3 — Servidor: sessão única E1.1 (**até 28 nov para CONNECT/DEFINE/LIST**; R/A seguem depois)

**Novo `sessions_run`** em `cloudIst/sessions.c` e declaração `sessions.h`:

1. `main.c` valida CLI e chama `datacenter_init`, `datacenter_configure`, `sessions_run`, `datacenter_destroy`. O servidor não pesquisa diretórios `.conf`.
2. Criar FIFO de registo com `mkfifo`. Ler CONNECT com campos binários na ordem contratada; dar atenção à atomicidade dos clientes. `sessions_run` é responsável pelo loop anfitrião.
3. Na **etapa 1.1**, a própria anfitriã atende um único cliente, abre FIFO request em modo de leitura, response em modo de escrita, envia specs e lê D/R/A/L/DISCONNECT.
4. Decodificar `VMType`/`Reservation` em variáveis **inicializadas a zero**; não aceitar ponteiros de origem remota; usar a API B para os casos de domínio. Construir respostas mesmo em erro.
5. Normal disconnect/EOF parcial/`EPIPE` levam a uma única passagem pelo cleanup, que chama `datacenter_disconnect_client` e fecha os dois FDs. Evitar bloquear indefinidamente na abertura quando o cliente morre entre CONNECT e handshake; abrir com estratégia `O_NONBLOCK`/timeout definida no contrato.
6. Testar ligação ao domínio mock mesmo que o DataCenter final B ainda não esteja pronto.

**Contrato de espera cancelável (novo, obrigatório):** o worker só chama `datacenter_reserve_for_client` para **uma tentativa**. `DC_RESERVE_RETRY` implica `poll(request_fd, POLLHUP | POLLERR, 200 ms)` sem consumir dados; ao detetar HUP/erro/shutdown, abandona a espera, chama cleanup uma vez e liberta o worker. Se o cliente continuar ligado, repete tentativa; `DC_RESERVE_ERROR` responde erro final; `DC_RESERVE_OK` responde sucesso final e marca `has_reserved`. Durante o `poll`, não segurar nem mutex da fila nem `DataCenter.lock`. **Não usar apenas `kill(pid,0)` como teste de ligação:** não distingue desconexão voluntária com processo ainda vivo e está sujeito a reutilização de PID.

**Primeira integração até 28 de novembro:** estabelecer CONNECT real, enviar DEFINE para tipo conhecido e obter LIST real através de `datacenter_snapshot_vms`, com o cliente e o servidor compilados das duas branches. **Não esperar por RESERVE/RUN e timeouts** para validar esta fronteira. Testar ABI e campos de resposta.

**Testes:** 1 cliente CONNECT/D/L; depois R/A/L quando B2/B3 estiverem prontos; client desliga antes de D, depois de R, depois de A; **cliente morto durante R em RETRY liberta worker e não deixa reserva**; morte durante handshake; cliente manda N bytes a menos num pedido e fecha; 2 clientes sequenciais. Capturar `stdout` do cliente e confirmar specs e LIST. **Aceite se:** CONNECT/DEFINE/LIST funcionam realmente até 28/11; FDs e FIFOs são libertados, servidor continua à espera da próxima sessão.

### A4 — Concorrência E1.2 e integração E2 (29 nov – 4 dez)

1. Criar **`max_clients` threads trabalhadoras logo no arranque**; não criar thread por cliente.
2. Definir fila limitada de CONNECT com `SessionQueue {pthread_mutex_t lock; pthread_cond_t not_empty, not_full; ...}`. A anfitriã é produtora; workers consumidores. Em `pthread_cond_wait`, usar `while` que repete condição. Fila contém **cópias** de nome request/response, `client_id`, `client_pid`, não pointers para buffer temporário.
3. Worker retira uma sessão, larga mutex da fila, faz handshake, gere comandos sequenciais, faz cleanup, regressa à fila. Nunca manter queue lock enquanto lê FIFOs ou chama `datacenter_*`.
4. `max_clients=1`: cliente 2 deve **esperar** se cliente 1 ocupa o único worker; a anfitriã pode ter pedido em fila mas não o declarar ligado antes de disponibilizar worker. Com 2/3 clientes, isolamento de request e response sem mensagens misturadas.
5. Tratar `SIGPIPE` no servidor (ignorar sinal, verificar `EPIPE` e fazer cleanup), `EINTR`, `O_NONBLOCK`, falhas de `pthread_create`, `pthread_mutex_init`, `mkfifo`, `open`, `close`.
6. Reunir com B: **já até 28/11** ter trocado CONNECT/D/L realmente; agora integrar R/A, teste de `DC_RESERVE_RETRY` + `POLLHUP` + cleanup, ownership, LIST global, PID e TIMEOUT. Não mudar o domínio sem falar com B.

**Aceite se:** três clientes simultâneos atendidos por dois workers sem deadlocks, FIFO de registo não entra em busy loop, worker regressa ao pool após morte do cliente, todos os dados do cliente certo regressam ao FIFO certo.

### A5 — Robustez e congelamento (5–10 dez)

- Completar matrizes E1/E2 do `04_INTEGRACAO_TESTES.md`, em especial SIGUSR1 enquanto `E` ou read; stress com 50–100 iterações e ausência de FDs/pipes residuais.
- Rever build incremental: `make clean && make`, `make` repetido sem recompilação indevida, `make clean` remove objetos/binários das duas pastas.
- Verificar caminhos com espaços? A CLI contém caminhos como argumentos isolados de shell; os comandos `.conf` do parser base não suportam espaços em paths — não acrescentar parser novo salvo exigência.
- Corrigir apenas erros do teu módulo; se uma falha vem de B, abrir issue/mensagem com reproducer e log, sem editar ficheiros dele.
- Preparar explicação de 10 minutos da arquitetura de FIFOs, atomicidade de CONNECT, FIFO directions, `pthread_cond_wait` e significado de `EINTR/EPIPE/SIGPIPE`.

## 4. Fluxo resumido de uma sessão: o que deve acontecer

```text
CLIENTE A                                     SERVIDOR A                         SERVIDOR B
mkfifo(req), mkfifo(resp)
open(reg); write(CONNECT único); close(reg) --> anfitriã: recebe e enfileira
open(req, WRONLY)                             worker: dequeue; open(req, RDONLY)
open(resp, RDONLY)                            worker: open(resp, WRONLY)
                                            --> datacenter_get_specs() ------> DataCenter
read(result + specs) <------------------------ write(result + specs)
D/R/A/L -> write campos --------------------> descodifica; chama função -----> DataCenter
read resposta <------------------------------ codifica resultado <----------- DataCenter
OP 2 ou EOF --------------------------------> cleanup ----------------------> datacenter_disconnect_client
unlink(req), unlink(resp)                    fecha FDs; worker fica livre
```

**Atenção:** os `open()` da figura podem usar `O_NONBLOCK` e reintentos/timeout conforme contrato para evitar deadlocks; a ordem lógica é obrigatória, não os flags exatos.

## 5. Testes por milestone, casos-limite e critérios finais

| Área | Teste de A | Resultado esperado |
|---|---|---|
| CONNECT | caminhos de 39 chars e de 40 chars | primeiro válido, segundo rejeitado localmente |
| CONNECT | 10 conectores simultâneos | registos não intercalados |
| CONNECT | cliente morre após write no FIFO registo | worker eventualmente libertado |
| API | `result=0`, `result=1`, EOF em cada campo | retorno e cleanup coerentes |
| DEFINE | strings curtas, 39/1023 chars, terminadores zero | payload fixo e sem bytes lixo |
| RESERVE | 1, 32, 33 itens; timeout 0, 1, `UINT_MAX` | validado segundo regra contratada |
| LIST | N=0, N>0, última VM no limite | output apenas no cliente, sem `show list` |
| Sessões | `max_clients=1`, dois clientes | segundo só obtém CONNECT quando worker livre |
| Sessões | 3 clientes em paralelo, `max_clients=2` | não mais de 2 ativos; 3.º atendido a seguir |
| Sessões | `SIGKILL` no cliente durante R que obteve `DC_RESERVE_RETRY` | `POLLHUP` observado; worker sai em tempo limitado; nenhuma reserva nem leak |
| Sessões | `SIGKILL` no cliente com reserva PENDING confirmada | EOF e cancelamento B; servidor continua |
| Sessões | `SIGKILL` no cliente com VMs running | worker livre; VMs continuam e reaper limpa |
| Sinais | SIGUSR1 durante `E`, stdin e read | erro `stderr`, disconnect fora do handler |
| I/O | `EINTR`, `EPIPE`, reader fecha entre writes | sem crash servidor e sem FD aberto a mais |
| Build | compilação isolada servidor/cliente e `clean` | comandos retornam 0 e nada gerado resta |

**Definition of Done de A:** primeira integração real CONNECT/D/L até 28/11 documentada; espera R cancelável sem segurar worker após morte cliente; todas as funções API implementadas e testadas; FIFO de registo + worker pool funcional; `SIGUSR1` cliente correto; todas as saídas/tamanhos wire validados; não alterou o domínio nem criou dependências desnecessárias. **Testes temporários com mocks são removidos da entrega.**

## 6. Preparação para a oral — perguntas que tens de responder

1. Porque é que CONNECT deve ser um único write no FIFO partilhado? O que é `PIPE_BUF`?
2. Porque é que só há uma thread anfitriã e **exatamente** `max_clients` workers criados antes dos clientes?
3. Como evita a condição de corrida quando a fila está vazia ou cheia? Porque usar `while` com `pthread_cond_wait`?
4. Como é que o servidor identifica o fim de um cliente que recebeu SIGKILL sem DISCONNECT? Porque não usar FIFO `O_RDWR`?
5. Porque é que não enviamos `sizeof(VMType)`/`sizeof(Reservation)` pelo pipe?
6. Porque não faz sentido chamar `cloudIst_disconnect` diretamente dentro do handler SIGUSR1?
7. Como são separados os FIFOs e os estados de cada cliente? Que estado é partilhado?
8. Porque `E` é executado no cliente e não enviado ao servidor?
9. Como impedir a deadlock na sequência de `open` de FIFOs? O que acontece quando o cliente morre durante a ligação?
10. O que distingue erro no protocolo de erro de reserva (`result != 0`)?

## 7. Git individual simplificado

```bash
git switch joao-branch
git fetch origin
git merge origin/main           # depois do commit M0, antes de começar
# trabalhar em A1/A2/A3/A4; commits pequenos por milestone
git status
git add client/ cloudIst/main.c cloudIst/sessions.c cloudIst/sessions.h cloudIst/Makefile common/filesystem.c common/filesystem.h
# NOTA: só adicionar ficheiros realmente modificados; usar -p se útil
git commit -m "Implement client protocol and session transport"
git push -u origin joao-branch
```

**Não fazer `git add .` às cegas** se existirem `.o`, binários, FIFOs ou mocks. Priorizar commits de tema único e `make` sempre antes de push. Em cada integração, usar o procedimento do documento `04`.
