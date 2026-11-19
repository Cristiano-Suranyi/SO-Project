# CloudIST — Parte 2 | 03. Contrato de integração entre A e B

**Versão:** `v1.0 FINAL` (19-11-2026) — **aprovada como referência interna para iniciar o desenvolvimento**, sem substituir o enunciado. As ambiguidades **[D] continuam por confirmar com o docente**; não presumir compatibilidade com testes automáticos. **A:** `joao-branch` (cliente e sessões); **B:** `suranyi-branch` (DataCenter e monitorização). O commit M0 comum é feito depois de ambos validarem o documento.

**Alterações consolidadas em v1.0:** (i) reserva com retorno `RETRY` para permitir cancelamento; (ii) monitor único com `term_sent_at`; (iii) sinalização e disconnect serializados pelo lock; (iv) primeira integração CONNECT/DEFINE/LIST até **28-11-2026**; (v) testes de `cpulimit`; **(vi) retenção da reserva expirada até a notificação estar resolvida, coordenando monitor e reaper sem alterar a interface A↔B**.

## 0. Legenda de autoridade

- **[E]**: nome, formato ou comportamento **imposto** pelo PDF da Parte 2, páginas 1–7.
- **[B]**: nome/estrutura **já fornecidos** no código base oficial.
- **[P]**: decisão proposta por nós; ambos têm de concordar antes de implementação.
- **[D]**: ambiguidade do enunciado; confirmar com professor se possível.

Em conflito: **PDF > assinaturas da API explicitamente exigidas > opções nossas**. Não adaptar unilateralmente o protocolo; uma única alteração requer atualizar este documento, headers e os dois testes de wire.

## 1. Fontes canónicas de tipos e constantes

1. **[B]** `common/constants.h`: `MAX_STRING_SIZE=40`, `MAX_PATH_SIZE=1024`, `MAX_PIPE_PATH_LENGTH=40`, `MAX_VM_ID_STRING=44`, `MAX_RESERVATIONS_ITEMS=32`, etc.
2. **[B]** `common/common.h`: `Resources`, `VMType`, `VM`, `Server`, `Reservation`. **[P]** acrescentar `#include <pthread.h>` explicitamente; manter um único header acessível aos dois executáveis.
3. **[P]** criar `common/protocol.h`: enum canónico `Opcode {CONNECT=1, DISCONNECT=2, DEFINE=3, RESERVE=4, EXE=5, LIST=6, NOOP=7}`. Os valores 1–6 são **[E]**; os nomes e `NOOP=7` vêm do `client/api.h` **[B]**, sendo `NOOP` **não especificado** pelo PDF e não utilizado no protocolo. Remover a definição duplicada do `client/api.h`, que deve incluir o header canónico.
4. **[P]** `common/protocol.h` define também:

```c
/* SÓ contrato de tipos; isto NÃO deve ser enviado com write(fd, &struct, sizeof struct). */
typedef struct {
    char vm_id[MAX_VM_ID_STRING];
    char vm_type_id[MAX_STRING_SIZE];
    int client_id;
    size_t server_id;
    char vm_state;
} VMListEntry;
```

5. **[P]** unificar `client/common.h`, `constants.h`, `filesystem.c/.h` com `common/`, retirando as cópias; o cliente passa a incluir `../common/common.h`, etc. Cada Makefile compila `../common/filesystem.c` para **um objeto local à respetiva pasta**, evitando partilhar o mesmo `.o` entre builds com flags diferentes.
6. A estrutura `Reservation` contém os arrays e ponteiros internos da base; **jamais enviar a estrutura bruta num FIFO**.

### 1.1 Campos adicionais acordados para `Reservation` [P]

**Inserir no final** da estrutura existente em `common/common.h` (B é dono da alteração):

```c
unsigned int timeout_seconds;      /* recebido de R, segundos */
unsigned int owner_client_id;       /* set no servidor, não transmitido em RESERVE */
pid_t owner_pid;                    /* set no servidor, não transmitido em RESERVE */
struct timespec start_time;         /* CLOCK_MONOTONIC, preenchido em RUN */
struct timespec term_sent_at;       /* instante REAL do SIGTERM, não o deadline */
unsigned int timeout_stage;         /* 0 = não iniciado; 1 = armado; 2 = TERM enviado; 3 = KILL enviado */
int timeout_notification_sent;      /* 1 apenas se kill(owner_pid, SIGUSR1) teve sucesso */
int timeout_notification_resolved;  /* 1 = enviada, dispensada ou tentativa falhada; autoriza cleanup */
int owner_connected;                /* alterado sob DataCenter.lock no disconnect */
```

Requer também `#include <time.h>` no header. **Só `timeout_seconds` atravessa o FIFO em `RESERVE`**. Os demais campos são preenchidos pelo servidor, protegidos por `DataCenter.lock`. O instante `term_sent_at` é registado **logo após a chamada a `kill(..., SIGTERM)`** para iniciar os dois segundos de tolerância; não calcular estes dois segundos a partir de `start_time + TIMEOUT`. Inicializar as duas flags de notificação a `0`. **Depois de `TERM_SENT`, a reserva lógica (dono, PID e PGIDs) é retida até `timeout_notification_resolved=1`, mesmo que o reaper recolha todos os filhos.** B pode manter um `pid_t pgid` por VM e/ou uma tabela privada de grupos de processo, sem alterar o wire. O seguimento de grupos ainda vivos tem de sobreviver à saída precoce do wrapper `cpulimit`. A definição final dos nomes é livre, mas mudar algum implica emenda expressa ao contrato antes de iniciar.

**[B/P]** `VM.client_id` já existe (`int`); B preenche-o usando o cliente dono quando cria uma VM. API do cliente usa `unsigned int` **[E]**, mas LIST envia `int` **[E]**: **[P]** validar `client_id <= INT_MAX` no cliente; este projeto usa apenas IDs positivos/não negativos representáveis em `int`.

## 2. Sintaxe da linha de comandos

**[E]** servidor: sete argumentos após executável, na ordem apresentada no PDF. `argv[6] = max_clients`, `argv[7] = FIFO_registo`; zero servidores, zero cores e zero clientes devem ser rejeitados **[P]**.

**[E]** cliente: ID, paths request/response/registo, `.conf` opcional; `Q` sai; `E <milissegundos>` espera localmente sem pedido FIFO.

**[P][D]** proposta interna para Exercício 2 (sujeita a confirmação pelo docente antes de submeter):

```text
R <reservation_id> <TIMEOUT> <vm_type_id> <amount> <server_id> [<vm_type_id> <amount> <server_id>]...
```

`TIMEOUT` é `unsigned int` decimal, segundos, sem sinal. Exemplo: `R R1 5 T1 2 1`. Os limites de número de pares continuam os de `common/constants.h`. O enunciado só refere parâmetro adicional e **não especifica a posição**; validar antes de congelar. `TIMEOUT=0` significa deadline imediato na hipótese inicial; **confirmar**.

## 3. Protocolo wire v1.0 (campos binários, sem padding)

**Regra invariável [E/P]:** concatenar campos pelo tamanho indicado, um a um; arrays de chars totalmente inicializados com `\0`, strings terminadas por `\0` se mais curtas; inteiros e `double` em **representação nativa C** do mesmo host; não adicionar cabeçalho, terminadores, CRLF, `struct` padding ou `strlen` na transmissão. Strings `char*` na tabela do PDF significam **campos de tamanho fixo** conforme sua nota p. 6.

| OP | Mensagem **cliente -> servidor** | Resposta **servidor -> cliente** | Autoridade |
|---|---|---|---|
| `1` | `char opcode=1`; `char req[40]`; `char resp[40]`; `unsigned int client_id`; **`pid_t client_pid` no fim** | `char result`; `size_t num_servers`; `size_t ram`; `size_t disk`; `double cpus` | Campos até ID [E]; sufixo PID [P][D] necessário no ex. 2 |
| `2` | `char opcode=2` | **nenhuma** | [E], tabela p. 5 |
| `3` | `char opcode=3`; `char id[40]`; `char input_folder[1024]`; `char exec_path[1024]`; `size_t ram`; `size_t disk`; `double cpu` | `char result` | [E] |
| `4` | `char opcode=4`; `char reservation_id[40]`; `size_t items_count`; por item: `char type_id[40]`; `size_t amount`; `size_t server_id`; **depois dos N itens: `unsigned int timeout_seconds`** | `char result` | Prefixo e itens [E]; sufixo TIMEOUT [P][D] necessário no ex. 2 |
| `5` | `char opcode=5`; `char reservation_id[40]` | `char result` | [E] |
| `6` | `char opcode=6` | `char result`; `size_t num_vms`; por VM: `char vm_id[44]`; `char vm_type_id[40]`; `int client_id`; `size_t server_id`; `char vm_state` | [E] |

**Diferenciação essencial:** a especificação **não** fixa `sizeof(pid_t)`, a posição do PID, nem a posição do TIMEOUT na trama (ex. 2). O contrato escolhe **PID no fim do CONNECT** e **TIMEOUT no fim do RESERVE** para preservar os prefixos do exercício 1. São **convenções internas, não garantias de compatibilidade com testes**. Se o docente indicar formato distinto, ambos o alteram simultaneamente. A assinatura obrigatória de `cloudIst_connect` **não muda**: a função usa `getpid()` internamente.

**Perguntas prioritárias ao docente:** (1) Qual a posição exata de `TIMEOUT` em `R`? (2) O PID de CONNECT tem tipo `pid_t` e é acrescentado no final da mensagem? (3) `TIMEOUT` é um `unsigned int` colocado após os itens de RESERVE? (4) Espera-se um handler efetivamente instalado no **servidor** (por exemplo para `SIGALRM`), ou é aceite uma thread de monitorização de prazos com sinais de terminação e handler de `SIGUSR1` no cliente? Enquanto não houver resposta, estes pontos ficam **[D] pendentes**.

**Cálculos ilustrativos em Linux x86_64:** com `sizeof(unsigned int)=4`, `sizeof(pid_t)=4`, `sizeof(size_t)=8`, `sizeof(double)=8`:

| Mensagem | Bytes esperados |
|---|---:|
| CONNECT pedido E1 | 85 |
| CONNECT pedido E2 | 89 |
| CONNECT resposta | 33 |
| DEFINE pedido | 2113 |
| RESERVE E2 pedido com N itens | `53 + 56N` |
| RUN pedido | 41 |
| DISCONNECT pedido / LIST pedido / result simples | 1 |
| LIST resposta com N VMs | `9 + 97N` |

**[P]** verificar `sizeof` local em teste, mas não substituir `size_t` por `uint64_t` no wire porque o enunciado pede `size_t`. `vm_state` é `char` com valor numérico correspondente a `VMState` (`0=RESERVED`, `1=RUNNING`, `2=TERMINATED`, da base); não é o texto da string.

### 3.1 Resultados e erro

- **[E]** `result=0` sucesso; qualquer outro byte é erro. Cliente converte para retorno `int` (`0`/`1`). Um erro de `read`, `write`, EOF antecipado ou `open` é erro de comunicação (retorno 1), nunca «operação concluída».
- **[P]** para respostas que incluem payload (CONNECT, LIST), servidor escreve o payload completo mesmo quando `result!=0`: specs a 0, ou `num_vms=0` em LIST. Assim o cliente nunca fica com framing indefinido.
- **[E]** DISCONNECT não espera byte de resposta. Cliente retorna 0 se o byte foi enviado e conseguiu fechar/limpar os FIFOs, 1 caso contrário (registar falhas de `unlink`).
- **[P]** nenhuma mensagem binária de erro textual na rede; logs vão para `stderr`, não para os FIFOs. `pretty_print_cloud_specs` e `print_vm` são o formato humano no processo cliente.

### 3.2 Registo atómico de clientes

**[P]** cada CONNECT (89 bytes na ABI acima) deve ser escrito no FIFO **partilhado de registo num único `write()`** e verificado `<= PIPE_BUF` obtido por `fpathconf(fd,_PC_PIPE_BUF)`. Não enviar os 5 campos com 5 chamadas `write`, pois conectores concorrentes podem intercalar bytes. Uma falha total/`EINTR` antes de escrever é tratada localmente; a escrita parcial inesperada é um erro grave, nunca misturar uma retransmissão fragmentária sem política de enquadramento.

Depois de estabelecida uma sessão, há um único cliente escritor no FIFO de pedidos e um único worker escritor no FIFO de respostas; `read_all` / `write_all` podem repetir I/O até completar cada campo. Os readers **não** devem tentar interpretar estruturas de C diretamente.

## 4. Protocolo de abertura/fecho dos FIFOs (sem circular waits)

1. **[E]** servidor (A) cria **só** o FIFO de registo (`mkfifo`, pathname do CLI), verifica que não substituiu arbitrariamente um ficheiro existente e remove-o no encerramento limpo.
2. **[E]** cliente (A) cria FIFO request e FIFO response, com paths validados. O cliente é **dono** da sua remoção; server não faz `unlink` a estes paths.
3. **[P]** cliente abre registo `O_WRONLY`, envia CONNECT **atómico**, fecha FD do registo.
4. **[P]** cliente abre FIFO request `O_WRONLY`; depois abre FIFO response `O_RDONLY`. Não espera CONNECT antes de abrir ambos: isso causaria deadlock.
5. **[P]** worker abre request `O_RDONLY|O_NONBLOCK` (não fica preso indefinidamente na abertura), depois tenta abrir response `O_WRONLY|O_NONBLOCK` em ciclo **com tempo máximo de handshake**, verificando `ENXIO` e se cliente ainda existe. Desliga `O_NONBLOCK` no request quando ambos estão ligados; usa `write_all` para enviar CONNECT e `read_all` para os comandos.
6. **[P]** se o cliente morreu entre CONNECT e abertura, o worker **nunca** deve ocupar o slot permanentemente (timeout finito e cleanup; após E2 também verificar PID).
7. **[P]** anfitriã mantém FIFO registo legível sem spin de EOF, p.ex. `open(O_RDONLY|O_NONBLOCK)` e um descritor escritor de manutenção próprio, depois passagem para leitura bloqueante ou `poll`. Este escritor de manutenção **só é aceitável no FIFO de registo**.
8. **[P]** worker não mantém uma ponta de escrita do FIFO de pedidos: precisa de observar `read()==0` quando o cliente fecha. Não usar `O_RDWR` para «evitar bloqueios», pois mascara desconexões.
9. Cliente desconecta: escreve OP=2 (ou, em falha súbita, fecha FD), fecha descritores e remove seus FIFOs; worker fecha FD, chama limpeza de sessão de B, e fica disponível.
10. **[P]** proteger o servidor contra `SIGPIPE` (ignorar sinal no processo e tratar `EPIPE` com cleanup). `EINTR` no read/write deve causar repetição ou propagação controlada quando há SIGUSR1.

**Exceção:** ao receber SIGUSR1 o cliente pode ter de interromper uma leitura bloqueante para fazer cleanup; não reinstalar `SA_RESTART` automaticamente para essa rotina sem testar. Um handler de sinal **não chama** `printf`, `malloc`, API do cliente ou `unlink`; usa `write(2,...)` e/ou `volatile sig_atomic_t`, com desconexão no fluxo normal.

## 5. Interface A -> B: novas funções que serão implementadas por B [P]

**Propostas exatas** a adicionar a `cloudIst/datacenter.h` na preparação M0. As funções abaixo **NÃO existem** na base inicial.

```c
/* Configuração sem leitura de .conf: preserva init/destroy existentes. */
int datacenter_configure(DataCenter *dc, size_t num_servers,
                         const Resources *per_server, size_t local_cores);

/* Obtém especificações imutáveis para o CONNECT. */
int datacenter_get_specs(DataCenter *dc, size_t *num_servers,
                         Resources *per_server);

/* Mantém datacenter_define_VM(dc, VMType *type) já existente [B]. */

/* Retorno INTERNO desta tentativa: 0=OK, 1=erro definitivo, 2=recursos temporariamente indisponíveis. */
typedef enum {
    DC_RESERVE_OK = 0,
    DC_RESERVE_ERROR = 1,
    DC_RESERVE_RETRY = 2
} DCReserveResult;

/* UMA tentativa atómica, sem sleep nem espera por recursos no DataCenter. */
int datacenter_reserve_for_client(DataCenter *dc, Reservation *request,
                                  unsigned int client_id, pid_t client_pid);

/* Verifica propriedade e passa reserva de PENDING para RUNNING. */
int datacenter_execute_for_client(DataCenter *dc,
                                  const char *reservation_id,
                                  unsigned int client_id);

/* Copia o estado corrente sob dc->lock; A faz free(*entries). */
int datacenter_snapshot_vms(DataCenter *dc, VMListEntry **entries,
                            size_t *count);

/* Cancela só reserva PENDING deste cliente e preserva VMs RUNNING. */
void datacenter_disconnect_client(DataCenter *dc, unsigned int client_id);
```

**Assinaturas existentes que NÃO devem ser alteradas:** `datacenter_init(DataCenter*)`, `datacenter_destroy(DataCenter*)`, `datacenter_define_VM(DataCenter*,VMType*)`; todas as seis operações `cloudIst_*` do `client/api.h`; `read_all` / `write_all` do filesystem (podem mudar implementação mas não contrato de retorno).

**Semântica da integração:**

- `configure`: reserva memória e inicializa servidores **sem** ler `.conf`; aceita parâmetros do `main`. `init` já criou `dc->lock` e reaper; `destroy` limpa tudo.
- `get_specs`: escreve `num_servers` e capacidade **por servidor** em `Resources`; os três valores são estáveis após configurar; retorna erro se não configurado.
- `define_VM`: regista VMType **globalmente**; os paths são absolutos no cliente quando possível; validação ocorre também no servidor.
- `reserve_for_client`: interpreta apenas os campos relevantes de `request` (`id`, `items_count`, `items[*].vm_type_id/amount/server_id`, `timeout_seconds`). Ignora ponteiros/contadores internos do cliente; copia metadados e preenche ownership no servidor. Executa **uma única tentativa atómica sob `dc->lock`**, com validação+reserva integral/rollback. Retorna `DC_RESERVE_OK` se fez commit; `DC_RESERVE_ERROR` para argumento inválido, ID duplicado, capacidade total impossível ou falha definitiva; `DC_RESERVE_RETRY` apenas se a reserva é válida mas os recursos **atuais** (ou um limite temporariamente saturado) impedem alocação. Em `RETRY` não altera reservas, VMs ou recursos e **não espera dentro do DataCenter**. Nenhum retorno intermédio é transmitido ao cliente; A gere a espera e só envia resposta final.
- `execute_for_client`: só arranca reserva PENDING de `(client_id, reservation_id)`, uma vez; inicia relógio de timeout e devolve erro se forks falharem.
- `snapshot_vms`: em sucesso devolve array alocado por B, mesmo quando vazio (`*count=0`, `*entries=NULL`), que A liberta com `free`. O snapshot deve incluir todas as VMs ainda alocadas; preservar ordem determinística por servidor e inserção, se possível.
- `disconnect_client`: idempotente, retorna sem estado parcial; reserva PENDING eliminada e recursos libertos; VMTypes persistem; reservas RUNNING/VMs permanecem sob reaper e timeout; **mesmo com zero VMs reaped, uma reserva expirada com notificação pendente não é destruída**; marca `owner_connected=0` **sob `dc->lock`** antes de poder completar o disconnect. O monitor verifica esse mesmo campo e, se sinalizar, emite o `SIGUSR1` enquanto ainda serializado pelo lock, evitando janela «verifica ligação -> unlock -> disconnect -> envia sinal». Isso só garante a ordem face ao disconnect **observado pelo servidor**, não elimina por completo a eventual reutilização de PID após morte abrupta do cliente.
- **[P][D]** chave de reserva `(owner_client_id, reservation_id)`, não apenas ID global. Podem coexistir `R1` do cliente 10 e `R1` do cliente 11; diretórios das VMs incluem namespace do dono, mas IDs visíveis podem manter o formato da Parte 1. Confirmar interpretação com docente.
- Nenhuma destas funções recebe FD FIFO; **B não conhece sessões, parser nem protocolo de mensagens**. A nunca lê `dc->reservations[]`/`dc->servers[]` diretamente para responder LIST: usa os helpers acordados.

### 5.1 Interface da anfitriã, implementada por A [P]

Adicionar a `cloudIst/sessions.h`:

```c
/* Implementa a anfitriã, pool de workers, fila e despacho de sessões. */
int sessions_run(DataCenter *dc, const char *register_fifo_path,
                 size_t max_clients);
```

`main.c` chama `datacenter_init`, `datacenter_configure`, `sessions_run`, `datacenter_destroy`. No uso normal, `sessions_run` serve pedidos indefinidamente; num erro fatal faz cleanup e retorna 1. Um mecanismo de shutdown gracioso do servidor pode ser acrescentado **só** se necessário aos testes, sem mudar a assinatura acima.

### 5.2 Estado privado da sessão (A)

Exemplo **de desenho**, não exigir struct pública: `ClientSession {unsigned int client_id; pid_t client_pid; char req_path[40]; char resp_path[40]; int req_fd; int resp_fd; int has_reserved;}`. `has_reserved=1` apenas depois de `reserve_for_client` devolver sucesso; não voltar a permitir `R` na mesma sessão, mesmo depois de correr/terminar a VM. Inicializar FDs em `-1`. **Ownership:** a sessão vive na stack do worker; a reserva corre independentemente e tem cópia dos IDs/PID.

### 5.3 Resultados de cada operação

| OP | O que A deve chamar | Retorno wire |
|---|---|---|
| CONNECT | `datacenter_get_specs` após abrir FIFOs | `result + specs` |
| DEFINE | `datacenter_define_VM` com `VMType` descodificado | `result` |
| RESERVE | validar `!has_reserved`; repetir tentativas de `datacenter_reserve_for_client` somente enquanto der `DC_RESERVE_RETRY` e cliente continuar ligado | **uma** resposta `result` no final; se sucesso, `has_reserved=1` |
| RUN | `datacenter_execute_for_client` | `result` |
| LIST | `datacenter_snapshot_vms`; escrever campos e `free` snapshot | `result + N + N*registos` |
| DISCONNECT / EOF | `datacenter_disconnect_client`, fechar FDs, devolver worker ao pool | nenhum |

### 5.4 Espera cancelável por recursos — contrato obrigatório entre A e B [P]

Este ponto substitui o ciclo `while(1) + sleep(1)` existente no DataCenter da Parte 1. **B nunca bloqueia o worker à espera de recursos.** A recebe o código `DC_RESERVE_RETRY` e pode observar a desconexão enquanto o pedido está pendente:

```text
worker A: ao receber R, validar limite de 1 reserva por sessão
repetir:
    rc = datacenter_reserve_for_client(dc, request, client_id, client_pid)
    se OK: marcar has_reserved=1; escrever resposta sucesso; terminar
    se ERROR: escrever resposta erro; terminar
    se RETRY: poll(req_fd, POLLHUP | POLLERR, 200 ms), sem ler dados
             se HUP/erro de sessão/shutdown: cancelar espera; cleanup e terminar
             senão: voltar a tentar
```

- `poll()` é feito **sobre a ponta de leitura do FIFO request do worker**, sem `O_RDWR` e sem manter um FD escritor fantasma. `POLLHUP` sinaliza que o cliente fechou a sua ponta de escrita; `EINTR` exige reavaliar flags, não assumir sucesso. Não consumir qualquer byte com `read()` durante esta espera (o cliente correto é sequencial).
- A repetição ocorre com um intervalo **proposto de 200 ms**, suficientemente curto para detetar morte e sem espera ativa; não há limite arbitrário de tentativas. A reserva pode continuar legitimamente à espera enquanto o cliente se mantiver ligado.
- A não chama `datacenter_disconnect_client` dentro de uma função B bloqueada, porque **não existe** tal função bloqueada. Assim que detetar `POLLHUP`, chama cleanup uma vez. Se o pedido nunca chegou a `OK`, B ainda não inseriu reserva nem debitou recursos.
- No intervalo entre `OK` e a escrita da resposta, o cliente pode morrer: `EPIPE`/EOF posterior faz A executar `disconnect_client`, anulando a reserva PENDING ou preservando RUNNING conforme o estado.
- B decide **sob o lock** se falta de recursos é temporária ou capacidade estruturalmente impossível. IDs duplicados e erros inválidos **nunca** dão RETRY. A não conhece `dc->lock`, `dc->servers[]` nem o algoritmo de alocação.

**Teste contratual mínimo:** cliente 10 mantém todos os recursos ocupados; cliente 11 pede R e fica em `RETRY`; matar cliente 11 com `SIGKILL`; o worker 11 fica livre em tempo limitado, não há reserva 11 no domínio e cliente 12 consegue CONNECT quando houver slot. Testar também a espera que termina naturalmente após o reaper libertar recursos.

## 6. Thread safety e lock ordering

- `SessionQueue.lock` (A) protege apenas fila, índices, `stop`, `not_empty` e `not_full`. Usar `while` nas condições `pthread_cond_wait`, nunca `if` isolado (acordares espúrios).
- `DataCenter.lock` (B) protege estado lógico de reservas e VMs e relacionamentos de ownership; qualquer thread com snapshot ou reaper usa este lock. Um **único lock global** é aceitável para esta dimensão de projeto.
- **Nunca executar FIFO `read`/`write`, `sleep`, `nanosleep`, `waitpid` bloqueante, cópias recursivas de diretórios grandes ou espera de disponibilidade com `DataCenter.lock` mantido**; alguns passos atuais de fork/copy durante `datacenter_execute` exigem refatoração cuidadosa por B, sem tornar visível estado incompleto.
- Para evitar ABA/ponteiros inválidos: não guardar `Reservation*` retirado do array para utilização depois de desbloquear se outra thread puder fazer `memmove`. Preferir procura por `(client_id,id)` sob lock ou índices validados sob o lock.
- É proibido aninhar lock da fila e lock do DataCenter; worker tira item da fila, larga lock, depois processa o domínio.
- Reaper é o **único** responsável por `waitpid` de VMs; timeout sinaliza processos, mas não os recolhe. Evitar `waitpid` também na thread timer. **Reaper e monitor só inspecionam/alteram o mesmo registo de reserva com `DataCenter.lock` adquirido**, inclusive durante a decisão de remover/compactar o array. Uma rotina **privada de B**, `reservation_try_finalize` (nome sugerido, sem nova API pública), concentra a condição de destruição e pode ser chamada por ambos sob esse lock; nunca retém ponteiros para fora da região crítica.

## 7. Política de tempo, sinais e ciclo de vida da reserva — Exercício 2

**[E]** se uma reserva excede a duração máxima, enviar SIGTERM às VMs em execução; se não terminarem dentro dos dois segundos seguintes ao SIGTERM, enviar SIGKILL **após esse intervalo**; de seguida notificar o cliente com SIGUSR1. O cliente imprime erro em `stderr` e desconecta. **[P]** contar o TIMEOUT desde o RUN efetivo e usar `CLOCK_MONOTONIC` (confirmar início exato com docente).

**Arquitetura preservada [P]:** **uma única thread monitor** inspeciona deadlines (p.ex., cada 100 ms), sem obrigatoriedade interna de `setitimer`/`SIGALRM`/self-pipe; o **reaper continua a ser o único a chamar `waitpid`**. Ambos partilham `DataCenter.lock`. O PDF fala em «signal handler» e **pode exigir um handler no servidor**: a dúvida [D] mantém-se, não se assume que o monitor por si só seja suficiente.

### 7.1 Estados e informação que tem de sobreviver ao reaper [P]

| `timeout_stage` | Significado | Próxima ação permitida |
|---|---|---|
| `0 NOT_STARTED` | R aceite, mas ainda sem RUN | Nenhuma contagem de timeout |
| `1 ARMED` | RUN aceite; `start_time` monotónico definido | Se VM/grupo vivo ultrapassar deadline, enviar SIGTERM |
| `2 TERM_SENT` | Enviado SIGTERM ao(s) grupo(s) vivo(s), `term_sent_at` registado imediatamente | Se terminarem, resolver notificação; caso contrário, **esperar até `term_sent_at + 2 s`** |
| `3 KILL_SENT` | Passaram pelo menos 2 s e ainda havia grupos vivos; enviado SIGKILL a esses grupos | Resolver notificação e aguardar recolha/limpeza final |

- **Retenção obrigatória:** quando a reserva entra em `TERM_SENT`, **o registo da reserva não pode ser destruído pelo reaper**, mesmo que `running_vms` chegue a zero. Devem continuar válidos `owner_client_id`, `owner_pid`, `owner_connected`, `timeout_stage`, `term_sent_at`, as duas flags de notificação e os PGIDs ainda geridos. O reaper pode marcar filhos como recolhidos e devolver recursos que comprovadamente deixaram de estar ocupados, **mas não pode eliminar o registo enquanto a notificação estiver pendente**.
- `timeout_notification_sent=1` significa que o `kill(owner_pid, SIGUSR1)` devolveu sucesso. `timeout_notification_resolved=1` significa que a decisão final já foi tomada: **enviada**, **dispensada porque o cliente está desligado/PID inválido**, ou **tentada e falhou** (registar erro, nomeadamente `ESRCH`/`EPERM`). Uma tentativa falhada não é reenviada indefinidamente. As flags começam em 0 e são alteradas apenas sob `DataCenter.lock`. A reserva em `ARMED` que termina naturalmente nunca precisa dessas flags para ser libertada.
- Uma VM pode ter o processo-wrapper `cpulimit` já recolhido e ainda ter descendentes no mesmo grupo. **Não confundir `running_vms==0` com ausência de workloads**. B conserva o PGID até confirmar que o grupo terminou; recursos de VM são devolvidos **uma única vez** quando não há processo associado ainda em execução. Evitar remoção antecipada de identificadores de grupo e impedir que `kill(-pgid, ...)` atinja grupos estranhos (PGID verificado, `>1`).

### 7.2 Interleavings monitor / reaper / desconexão [P]

1. **Antes do timeout:** se todos os filhos foram recolhidos **e** os grupos de processos terminaram, o reaper pode finalizar uma reserva `ARMED` sem SIGUSR1. Se o monitor chegar primeiro ao deadline e encontrar grupos ainda vivos, sinaliza-os enquanto tem o lock, regista `term_sent_at` e passa a `TERM_SENT` **antes de o reaper conseguir destruir a reserva**.
2. **Depois de SIGTERM:** o reaper pode recolher imediatamente todos os filhos, atualizar contadores e libertar os recursos já inativos, mas **mantém o objeto da reserva com `timeout_notification_resolved=0`**. O monitor continua a encontrá-la nos varrimentos seguintes. Se todos os grupos já terminaram, resolve a notificação e só então admite finalização; se ainda vivem, espera pelo prazo de tolerância.
3. **Após os dois segundos:** se `agora >= term_sent_at + 2 s` e persistirem grupos, o monitor envia SIGKILL aos grupos ainda ativos, avança a `KILL_SENT` e **resolve a notificação nessa fase**, sem bloquear à espera de `waitpid`. A recolha dos filhos e a confirmação de ausência de grupos continuam a cargo do reaper/rotina de limpeza de B. **Nunca** enviar SIGKILL antes dos dois segundos; dispensá-lo se os grupos já terminaram.
4. **Envio de SIGUSR1 e disconnect:** para resolver a notificação, o monitor toma `dc->lock`, testa `!timeout_notification_resolved`, `owner_connected` e `owner_pid > 0` e, se aplicável, executa **`kill(owner_pid, SIGUSR1)` ainda sob o lock**. Marca `timeout_notification_sent` apenas se a chamada teve sucesso, e `timeout_notification_resolved=1` em qualquer resultado final (incluindo cliente já desligado e erro da chamada). `datacenter_disconnect_client` usa **o mesmo lock** para marcar `owner_connected=0`; se ganhar primeiro, o sinal é dispensado, se o monitor ganhar primeiro, a emissão precede o disconnect observado. O servidor não pode garantir vida do PID após morte abrupta ainda não detetada nem eliminar totalmente reutilização do PID [limitação conhecida].
5. **Destruição em apenas um sítio:** B usa um helper **privado** de finalização, invocado sob `DataCenter.lock` pelo reaper **ou** monitor. Só destrói/compacta a reserva quando: **(i)** todos os filhos da reserva estão recolhidos, **(ii)** nenhum grupo associado continua a executar, **(iii)** todas as referências/recursos das VMs foram limpos uma única vez e **(iv)** a reserva nunca expirou **ou** `timeout_notification_resolved==1`. Em `TERM_SENT`/`KILL_SENT` pendente, (iv) é obrigatoriamente falso. Não guardar `Reservation*` após unlock nem continuar uma iteração com ponteiro/índice invalidado por `memmove`.
6. **Shutdown:** parar/juntar monitor e reaper antes de destruir `DataCenter.lock` e a memória de reservas; manter a mesma regra de limpeza e não deixar filhos/grupos ativos descontrolados. Não dormir nem executar `waitpid` bloqueante com o lock adquirido.

**Invariante decisiva:** `timeout_stage >= TERM_SENT && !timeout_notification_resolved` implica **reserva lógica ainda válida**, independentemente de `running_vms`. O envio de SIGUSR1 é **no máximo uma vez** por reserva expirada; a libertação de memória/recursos é **exatamente uma vez** sob o lock. Nenhuma função pública adicional é necessária na fronteira A↔B.

**Itens [D] para o docente — não resolvidos pela revisão:** (i) obrigatoriedade de handler real no servidor; (ii) `TIMEOUT=0`; (iii) início do contador quando RUN lança várias VMs; (iv) se a notificação após TERM com terminação rápida e após KILL com processos ainda a ser recolhidos corresponde à ordem temporal exigida. **Continuam igualmente [D] as posições do PID e TIMEOUT no wire, a sintaxe R e a interpretação de DISCONNECT descritas acima.**

## 8. Falhas e cleanup

| Falha | Dono | Efeito exigido/acordado |
|---|---|---|
| `mkfifo` ou FIFO registado inválido | A | Erro em stderr, fechar recursos criados; não apagar FIFO alheio |
| Cliente desaparece durante handshake | A | Terminar tentativa com timeout finito, libertar worker, B limpa reserva (se criada) |
| Cliente fecha request sem DISCONNECT | A/B | EOF -> worker chama `datacenter_disconnect_client`; nunca matar VMs RUNNING |
| `read()` curto, `EINTR`, EOF parcial | A | Distinguir dados completos de erro/desconexão; não considerar campo incompleto válido |
| `write()` com `EPIPE`/SIGPIPE | A | Ignorar SIGPIPE globalmente, falha de canal -> limpeza de sessão |
| Falha de `malloc` durante reserva | B | Rollback integral e retorno 1; não reduzir disponibilidade parcialmente |
| Servidor sem recursos temporários | A/B | B retorna `DC_RESERVE_RETRY` **sem esperar**; A faz `poll` no request FD por 200 ms, verifica HUP/shutdown e repete ou liberta worker. |
| Fork parcial | B | Não deixar contadores de VMs ou estado pendente incoerentes; finalizar/limpar processos já lançados |
| Timeout ao mesmo tempo que exit natural | B | Serializar sob `dc->lock`: se TERM veio primeiro, reaper **retém** reserva até `timeout_notification_resolved=1`; se saída integral veio antes, finaliza normalmente sem sinal |
| Cliente já desligado no timeout | A/B | A observa EOF e marca disconnect sob `dc->lock`; B termina VMs mas não emite SIGUSR1 se `owner_connected=0`; sem janela check/unlock/kill |
| SIGUSR1 enquanto cliente lê/escreve | A | Handler seguro, operação interrumpida, desconexão no fluxo normal |
| Falha ao libertar FIFO | A | `unlink` idempotente em cleanup; reportar falha sem apagar path diferente |

**Teste dirigido desta garantia:** workload que termina imediatamente ao receber SIGTERM, permitindo que o reaper recolha a última VM antes do varrimento seguinte do monitor. A reserva expirada permanece válida até SIGUSR1 ser enviado (ou dispensado por disconnect); após isso, fica completamente limpa, sem sinal duplicado, double-free ou recursos pendentes. Ver `04_INTEGRACAO_TESTES.md`, §5.4.

## 9. Como congelar e modificar este contrato

- M0 conjunto: revisar dúvidas, adicionar **somente** headers/ajustes estruturais de contrato acordados, sem implementar o projeto; fazer commit na `main`, e cada pessoa atualiza a sua branch **antes** de começar.
- Assinaturas públicas e layout wire são **estáveis** desde M0. B pode mudar funções `static` internas à vontade; A pode mudar helpers locais do cliente, não o contrato.
- Qualquer mudança a campo enviado, ordem, assinatura ou regra de ownership exige mensagem ao colega, atualização desta versão e um commit isolado de contrato antes de alterações dependentes.
- Testar com `printf`/`sizeof` ou dumps hexadecimais locais (não no código final) os dois lados; fixar casos de teste CONNECT, DEFINE, RESERVE e LIST como *golden vectors* do projeto.
- **Aprovação em duas etapas:** primeiro A e B aprovam os nomes, assinaturas, status `DC_RESERVE_*`, ownership e framing do **contrato interno v1.0 FINAL**; depois validam com o docente os pontos marcados [D], especialmente posição de `TIMEOUT`, extensão CONNECT/RESERVE e exigência de handler do servidor. O projeto pode ser trabalhado com interpretação provisória acordada, mas **não considerar conformidade com testes automáticos resolvida** sem essa confirmação.
- **Data-alvo não negociável para a equipa:** até **28 de novembro**, primeiro ensaio real cliente-servidor com CONNECT, DEFINE e LIST, mesmo que RESERVE/RUN/TIMEOUT ainda sejam stubs ou tenham comportamento parcial. Documentar `git commit` e resultados do ensaio; se falhar, tratar integração como prioridade antes de acrescentar funcionalidades.
