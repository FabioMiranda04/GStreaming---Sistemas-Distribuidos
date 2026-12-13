/* StreamSala em C: servidor de salas, transmissor e espectador (GStreamer + GIO).
 * Controle: linhas de texto sobre TCP. Mídia: RTP/UDP direto do transmissor a cada espectador,
 * com rtpbin: os relatórios RTCP (SR) do transmissor permitem sincronizar áudio e vídeo.
 *
 *   espectador -> servidor : ENTRAR viewer <sala> <4 portas> | PING <t>
 *   transmissor -> servidor: ENTRAR host <sala> | PONG <id> <t>
 *   servidor -> clientes   : OK | ERRO <motivo> | NOVO <id> <ip> <4 portas> | SAIU <id>
 *                            PING <id> <t> | PONG <t> | FIM
 */
#include "nucleo.h"
#include <gst/gst.h>
#include <gst/video/videooverlay.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_ESPECTADORES 5
#define TAM_LINHA 256
#define NPORTAS 4 /* RTP vídeo, RTCP vídeo, RTP áudio, RTCP áudio */

void *janela_video;
void (*ao_avisar)(const char *);
void (*ao_encerrar)(void);

static GMainLoop *laco;
static volatile sig_atomic_t interrompido;
static int codigo_saida;

/* ---------- conexão TCP orientada a linhas (usada pelos três papéis) ---------- */

typedef struct Conexao Conexao;
typedef void (*AoReceber)(Conexao *, char *linha);
typedef void (*AoFechar)(Conexao *);

struct Conexao {
    GSocketConnection *soquete;
    char buf[TAM_LINHA];
    gsize usado;
    AoReceber ao_receber;
    AoFechar ao_fechar;
    /* campos usados apenas pelo servidor */
    char sala[33];
    int papel; /* 0 = ainda não entrou, 'h' = transmissor, 'v' = espectador */
    int id, porta[NPORTAS];
};

static void enviar(Conexao *c, const char *formato, ...) G_GNUC_PRINTF(2, 3);
static void enviar(Conexao *c, const char *formato, ...)
{
    va_list args;
    va_start(args, formato);
    char *linha = g_strdup_vprintf(formato, args);
    va_end(args);
    GOutputStream *saida = g_io_stream_get_output_stream(G_IO_STREAM(c->soquete));
    GSocket *sock = g_socket_connection_get_socket(c->soquete);
    /* shortcut: escrita síncrona limitada a 2 s; usar fila assíncrona se houver muitos clientes.
     * O timeout volta a 0 depois porque também derrubaria a leitura ociosa. */
    g_socket_set_timeout(sock, 2);
    g_output_stream_write_all(saida, linha, strlen(linha), NULL, NULL, NULL);
    g_output_stream_write_all(saida, "\n", 1, NULL, NULL, NULL);
    g_socket_set_timeout(sock, 0);
    g_free(linha);
}

static void ler(Conexao *c);

static void ao_ler(GObject *origem, GAsyncResult *res, gpointer dado)
{
    Conexao *c = dado;
    gssize n = g_input_stream_read_finish(G_INPUT_STREAM(origem), res, NULL);
    if (n > 0) {
        c->usado += n;
        char *fim;
        while ((fim = memchr(c->buf, '\n', c->usado)) != NULL) {
            *fim = '\0';
            gsize tam = fim - c->buf + 1;
            c->ao_receber(c, g_strchomp(c->buf));
            memmove(c->buf, c->buf + tam, c->usado - tam);
            c->usado -= tam;
        }
        if (c->usado < sizeof c->buf) {
            ler(c);
            return;
        }
        /* linha maior que o limite: cliente inválido, desconecta */
    }
    c->ao_fechar(c);
    g_object_unref(c->soquete);
    g_free(c);
}

static void ler(Conexao *c)
{
    g_input_stream_read_async(g_io_stream_get_input_stream(G_IO_STREAM(c->soquete)),
                              c->buf + c->usado, sizeof c->buf - c->usado,
                              G_PRIORITY_DEFAULT, NULL, ao_ler, c);
}

static Conexao *nova_conexao(GSocketConnection *s, AoReceber r, AoFechar f)
{
    Conexao *c = g_new0(Conexao, 1);
    c->soquete = g_object_ref(s);
    c->ao_receber = r;
    c->ao_fechar = f;
    g_socket_set_timeout(g_socket_connection_get_socket(s), 0);
    return c;
}

/* ---------- servidor de salas ---------- */

static GList *clientes;
static int proximo_id = 1;

static int sala_valida(const char *s)
{
    size_t n = strlen(s);
    if (n < 1 || n > 32) return 0;
    for (; *s; s++)
        if (!g_ascii_isalnum(*s) && *s != '_' && *s != '-') return 0;
    return 1;
}

static Conexao *transmissor_de(const char *sala)
{
    for (GList *l = clientes; l; l = l->next) {
        Conexao *c = l->data;
        if (c->papel == 'h' && !strcmp(c->sala, sala)) return c;
    }
    return NULL;
}

static int contar_espectadores(const char *sala)
{
    int n = 0;
    for (GList *l = clientes; l; l = l->next) {
        Conexao *c = l->data;
        if (c->papel == 'v' && !strcmp(c->sala, sala)) n++;
    }
    return n;
}

/* O IP vem do soquete, nunca da mensagem: ninguém consegue apontar a mídia para terceiros. */
static void avisar_novo(Conexao *host, Conexao *v)
{
    GSocketAddress *end = g_socket_connection_get_remote_address(v->soquete, NULL);
    if (!end) return;
    char *ip = g_inet_address_to_string(g_inet_socket_address_get_address(G_INET_SOCKET_ADDRESS(end)));
    enviar(host, "NOVO %d %s %d %d %d %d", v->id, ip, v->porta[0], v->porta[1], v->porta[2], v->porta[3]);
    g_free(ip);
    g_object_unref(end);
}

static int portas_validas(const int *p)
{
    for (int i = 0; i < NPORTAS; i++)
        if (p[i] < 1024 || p[i] > 65535) return 0;
    return 1;
}

static void entrar(Conexao *c, const char *papel, const char *sala, const int *portas)
{
    if (c->papel || !sala_valida(sala)) {
        enviar(c, "ERRO sala invalida (use 1 a 32 letras, numeros, - ou _)");
        return;
    }
    Conexao *host = transmissor_de(sala);
    if (!strcmp(papel, "host")) {
        if (host) {
            enviar(c, "ERRO esta sala ja tem uma transmissao ativa");
            return;
        }
        c->papel = 'h';
        g_strlcpy(c->sala, sala, sizeof c->sala);
        enviar(c, "OK %d", c->id);
        for (GList *l = clientes; l; l = l->next) {
            Conexao *v = l->data;
            if (v->papel == 'v' && !strcmp(v->sala, sala)) avisar_novo(c, v);
        }
    } else if (!strcmp(papel, "viewer") && portas_validas(portas)) {
        if (contar_espectadores(sala) >= MAX_ESPECTADORES) {
            enviar(c, "ERRO a sala atingiu o limite de %d espectadores", MAX_ESPECTADORES);
            return;
        }
        c->papel = 'v';
        memcpy(c->porta, portas, sizeof c->porta);
        g_strlcpy(c->sala, sala, sizeof c->sala);
        enviar(c, "OK %d", c->id);
        if (host) avisar_novo(host, c);
    } else {
        enviar(c, "ERRO pedido invalido");
        return;
    }
    printf("sala %s: %s %d entrou\n", sala, c->papel == 'h' ? "transmissor" : "espectador", c->id);
}

static void servidor_recebe(Conexao *c, char *linha)
{
    char papel[8], sala[64], t[32];
    int p[NPORTAS] = {0}, id;
    if (sscanf(linha, "ENTRAR %7s %63s %d %d %d %d", papel, sala, &p[0], &p[1], &p[2], &p[3]) >= 2) {
        entrar(c, papel, sala, p);
    } else if (c->papel == 'v' && sscanf(linha, "PING %31s", t) == 1) {
        Conexao *host = transmissor_de(c->sala);
        if (host) enviar(host, "PING %d %s", c->id, t);
    } else if (c->papel == 'h' && sscanf(linha, "PONG %d %31s", &id, t) == 2) {
        for (GList *l = clientes; l; l = l->next) {
            Conexao *v = l->data;
            if (v->id == id && v->papel == 'v' && !strcmp(v->sala, c->sala)) enviar(v, "PONG %s", t);
        }
    }
}

static void servidor_fechou(Conexao *c)
{
    clientes = g_list_remove(clientes, c);
    if (!c->papel) return;
    printf("sala %s: %s %d saiu\n", c->sala, c->papel == 'h' ? "transmissor" : "espectador", c->id);
    if (c->papel == 'h') {
        for (GList *l = clientes; l; l = l->next) {
            Conexao *v = l->data;
            if (v->papel == 'v' && !strcmp(v->sala, c->sala)) enviar(v, "FIM");
        }
    } else {
        Conexao *host = transmissor_de(c->sala);
        if (host) enviar(host, "SAIU %d", c->id);
    }
}

static gboolean ao_conectar(GSocketService *s, GSocketConnection *soquete, GObject *o, gpointer d)
{
    Conexao *c = nova_conexao(soquete, servidor_recebe, servidor_fechou);
    c->id = proximo_id++;
    clientes = g_list_prepend(clientes, c);
    ler(c);
    return TRUE;
}

int iniciar_servidor(int porta)
{
    GSocketService *servico = g_socket_service_new();
    GInetAddress *qualquer = g_inet_address_new_any(G_SOCKET_FAMILY_IPV4);
    GSocketAddress *end = g_inet_socket_address_new(qualquer, porta);
    GError *erro = NULL;
    if (!g_socket_listener_add_address(G_SOCKET_LISTENER(servico), end, G_SOCKET_TYPE_STREAM,
                                       G_SOCKET_PROTOCOL_TCP, NULL, NULL, &erro)) {
        fprintf(stderr, "Nao foi possivel abrir a porta %d: %s\n", porta, erro->message);
        g_clear_error(&erro);
        g_object_unref(servico);
        return 0;
    }
    g_signal_connect(servico, "incoming", G_CALLBACK(ao_conectar), NULL);
    printf("StreamSala: servidor escutando na porta %d\n", porta);
    return 1;
}

/* ---------- clientes (transmissor e espectador) ---------- */

static GstElement *fluxo;
static Conexao *servidor;
static int espectadores;
static int modo_teste;
static double rtt_ms = -1;
static gint64 instante_entrada, instante_primeiro_quadro;
static gint quadros, quadros_total, pacotes_audio, relatorios_rtcp;

static void avisar(const char *formato, ...) G_GNUC_PRINTF(1, 2);
static void avisar(const char *formato, ...)
{
    va_list args;
    va_start(args, formato);
    char *texto = g_strdup_vprintf(formato, args);
    va_end(args);
    puts(texto);
    if (ao_avisar) ao_avisar(texto);
    g_free(texto);
}

static guint encerramento_pendente;

static gboolean encerrar_depois(gpointer d)
{
    encerramento_pendente = 0;
    parar_sessao();
    ao_encerrar();
    return FALSE;
}

static void sair(int codigo)
{
    codigo_saida = codigo;
    /* com janela, só a sessão termina; adiado porque estamos dentro de um callback dela */
    if (!ao_encerrar) g_main_loop_quit(laco);
    else if (!encerramento_pendente) encerramento_pendente = g_idle_add(encerrar_depois, NULL);
}

static gboolean ao_barramento(GstBus *bus, GstMessage *msg, gpointer d)
{
    if (GST_MESSAGE_TYPE(msg) == GST_MESSAGE_ERROR) {
        GError *erro = NULL;
        char *detalhe = NULL;
        gst_message_parse_error(msg, &erro, &detalhe);
        avisar("Erro de mídia (%s): %s", GST_OBJECT_NAME(msg->src), erro->message);
        if (detalhe) fprintf(stderr, "%s\n", detalhe);
        g_clear_error(&erro);
        g_free(detalhe);
        sair(1);
    }
    return TRUE;
}

static int criar_fluxo(const char *descricao)
{
    GError *erro = NULL;
    fluxo = gst_parse_launch(descricao, &erro);
    if (erro) {
        avisar("Falha ao montar o pipeline: %s", erro->message);
        g_clear_error(&erro);
        return 0;
    }
    GstBus *bus = gst_element_get_bus(fluxo);
    gst_bus_add_watch(bus, ao_barramento, NULL);
    gst_object_unref(bus);
    GstElement *tela = gst_bin_get_by_name(GST_BIN(fluxo), "tela");
    if (tela) {
        gst_video_overlay_set_window_handle(GST_VIDEO_OVERLAY(tela), (guintptr)janela_video);
        gst_object_unref(tela);
    }
    return 1;
}

static void emitir_destino(const char *sinal, const char *ip, const int *portas)
{
    for (int i = 0; i < NPORTAS; i++) {
        char nome[16];
        snprintf(nome, sizeof nome, "envio_%d", i);
        GstElement *e = gst_bin_get_by_name(GST_BIN(fluxo), nome);
        g_signal_emit_by_name(e, sinal, ip, portas[i]);
        gst_object_unref(e);
    }
}

typedef struct { char ip[64]; int porta[NPORTAS]; } Destino;
static GHashTable *destinos; /* id do espectador -> Destino */

static void transmissor_recebe(Conexao *c, char *linha)
{
    Destino d;
    int id;
    char t[32];
    if (sscanf(linha, "NOVO %d %63s %d %d %d %d", &id, d.ip, &d.porta[0], &d.porta[1], &d.porta[2],
               &d.porta[3]) == 6) {
        g_hash_table_insert(destinos, GINT_TO_POINTER(id), g_memdup2(&d, sizeof d));
        emitir_destino("add", d.ip, d.porta);
        avisar("Ao vivo. Espectador %d entrou (%s). Total: %d", id, d.ip, ++espectadores);
    } else if (sscanf(linha, "SAIU %d", &id) == 1) {
        Destino *x = g_hash_table_lookup(destinos, GINT_TO_POINTER(id));
        if (!x) return;
        emitir_destino("remove", x->ip, x->porta);
        g_hash_table_remove(destinos, GINT_TO_POINTER(id));
        avisar("Ao vivo. Espectador %d saiu. Total: %d", id, --espectadores);
    } else if (sscanf(linha, "PING %d %31s", &id, t) == 2) {
        enviar(c, "PONG %d %s", id, t);
    } else if (g_str_has_prefix(linha, "OK")) {
        gst_element_set_state(fluxo, GST_STATE_PLAYING);
        avisar("Ao vivo. Aguardando espectadores.");
    } else if (g_str_has_prefix(linha, "ERRO ")) {
        avisar("Servidor recusou: %s", linha + 5);
        sair(2);
    }
}

static void espectador_recebe(Conexao *c, char *linha)
{
    gint64 t;
    if (sscanf(linha, "PONG %" G_GINT64_FORMAT, &t) == 1) {
        rtt_ms = (g_get_monotonic_time() - t) / 1000.0;
    } else if (g_str_has_prefix(linha, "OK")) {
        avisar("Na sala. Aguardando vídeo...");
    } else if (!strcmp(linha, "FIM")) {
        avisar("O transmissor encerrou a sala.");
        sair(0);
    } else if (g_str_has_prefix(linha, "ERRO ")) {
        avisar("Servidor recusou: %s", linha + 5);
        sair(2);
    }
}

static void servidor_perdido(Conexao *c)
{
    servidor = NULL;
    avisar("Conexão com o servidor encerrada.");
    sair(1);
}

static int conectar(const char *endereco, AoReceber receber)
{
    GSocketClient *cliente = g_socket_client_new();
    GError *erro = NULL;
    g_socket_client_set_timeout(cliente, 5);
    GSocketConnection *s = g_socket_client_connect_to_host(cliente, endereco, PORTA_PADRAO, NULL, &erro);
    g_object_unref(cliente);
    if (!s) {
        avisar("Não foi possível conectar a %s: %s", endereco, erro->message);
        g_clear_error(&erro);
        return 0;
    }
    servidor = nova_conexao(s, receber, servidor_perdido);
    g_object_unref(s);
    ler(servidor);
    return 1;
}

static const struct { int largura, altura, kbps; } QUALIDADES[] = {
    {854, 480, 1200}, {1280, 720, 2500}, {1920, 1080, 4500}};
static int qualidade = 1, mudo, monitor;

static void aplicar_qualidade(void)
{
    GstElement *filtro = gst_bin_get_by_name(GST_BIN(fluxo), "qualidade");
    GstElement *codificador = gst_bin_get_by_name(GST_BIN(fluxo), "codificador");
    if (filtro && codificador) {
        GstCaps *caps = gst_caps_new_simple(
            "video/x-raw", "format", G_TYPE_STRING, "I420", "width", G_TYPE_INT, QUALIDADES[qualidade].largura,
            "height", G_TYPE_INT, QUALIDADES[qualidade].altura, "framerate", GST_TYPE_FRACTION, 30, 1,
            "pixel-aspect-ratio", GST_TYPE_FRACTION, 1, 1, NULL);
        g_object_set(filtro, "caps", caps, NULL);
        g_object_set(codificador, "bitrate", QUALIDADES[qualidade].kbps, NULL);
        gst_caps_unref(caps);
    }
    if (filtro) gst_object_unref(filtro);
    if (codificador) gst_object_unref(codificador);
}

static void aplicar_mudo(void)
{
    GstElement *mic = gst_bin_get_by_name(GST_BIN(fluxo), "mic");
    if (mic) {
        g_object_set(mic, "mute", (gboolean)mudo, NULL);
        gst_object_unref(mic);
    }
}

void definir_qualidade(int indice)
{
    if (indice < 0 || indice >= (int)G_N_ELEMENTS(QUALIDADES)) return;
    qualidade = indice;
    if (fluxo) aplicar_qualidade();
}

void definir_mudo(int valor)
{
    mudo = valor;
    if (fluxo) aplicar_mudo();
}

void definir_monitor(int indice) { monitor = indice; }

int iniciar_transmissor(const char *endereco, const char *sala)
{
    char *video = modo_teste
        ? g_strdup("videotestsrc is-live=true pattern=ball")
        : g_strdup_printf("d3d11screencapturesrc show-cursor=true monitor-index=%d ! d3d11download", monitor);
    const char *audio = modo_teste ? "audiotestsrc is-live=true wave=ticks volume=0.2" : "autoaudiosrc";
    const char *previa = modo_teste ? "fakesink sync=false"
                         : janela_video ? "d3d11videosink name=tela sync=false" : "autovideosink sync=false";
    char *desc = g_strdup_printf(
        "rtpbin name=rb "
        "%s ! videoconvert ! videoscale add-borders=true ! videorate ! "
        "capsfilter name=qualidade ! tee name=t "
        "t. ! queue leaky=downstream max-size-buffers=2 ! videoconvert ! %s "
        "t. ! queue leaky=downstream max-size-buffers=2 ! "
        "x264enc name=codificador tune=zerolatency speed-preset=ultrafast key-int-max=30 ! "
        "video/x-h264,profile=constrained-baseline ! rtph264pay config-interval=1 pt=96 ! rb.send_rtp_sink_0 "
        "%s ! queue ! audioconvert ! audioresample ! volume name=mic ! opusenc ! rtpopuspay pt=97 ! rb.send_rtp_sink_1 "
        "rb.send_rtp_src_0 ! multiudpsink name=envio_0 sync=false async=false "
        "rb.send_rtcp_src_0 ! multiudpsink name=envio_1 sync=false async=false "
        "rb.send_rtp_src_1 ! multiudpsink name=envio_2 sync=false async=false "
        "rb.send_rtcp_src_1 ! multiudpsink name=envio_3 sync=false async=false",
        video, previa, audio);
    int ok = criar_fluxo(desc);
    g_free(desc);
    g_free(video);
    if (!ok) return 0;
    aplicar_qualidade();
    aplicar_mudo();
    if (!conectar(endereco, transmissor_recebe)) return 0;
    destinos = g_hash_table_new_full(NULL, NULL, NULL, g_free);
    enviar(servidor, "ENTRAR host %s", sala);
    return 1;
}

static GstPadProbeReturn contar_quadro(GstPad *pad, GstPadProbeInfo *info, gpointer d)
{
    if (!instante_primeiro_quadro) {
        instante_primeiro_quadro = g_get_monotonic_time();
        printf("Primeiro quadro apos %.2f s\n", (instante_primeiro_quadro - instante_entrada) / 1e6);
    }
    g_atomic_int_inc(&quadros);
    g_atomic_int_inc(&quadros_total);
    return GST_PAD_PROBE_OK;
}

static GstPadProbeReturn contar_audio(GstPad *pad, GstPadProbeInfo *info, gpointer d)
{
    g_atomic_int_inc(&pacotes_audio);
    return GST_PAD_PROBE_OK;
}

static GstPadProbeReturn contar_rtcp(GstPad *pad, GstPadProbeInfo *info, gpointer d)
{
    g_atomic_int_inc(&relatorios_rtcp);
    return GST_PAD_PROBE_OK;
}

static GstPad *observar(const char *nome, GstPadProbeCallback f)
{
    GstElement *e = gst_bin_get_by_name(GST_BIN(fluxo), nome);
    GstPad *pad = gst_element_get_static_pad(e, "src");
    gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_BUFFER, f, NULL, NULL);
    gst_object_unref(e);
    return pad;
}

static GstPad *pad_video;

static gboolean mostrar_estatisticas(gpointer d)
{
    static gint64 anterior;
    gint64 agora = g_get_monotonic_time();
    int n = g_atomic_int_and((guint *)&quadros, 0);
    double fps = anterior ? n * 1e6 / (agora - anterior) : 0;
    anterior = agora;
    if (servidor) enviar(servidor, "PING %" G_GINT64_FORMAT, agora);

    int larg = 0, alt = 0;
    GstCaps *caps = gst_pad_get_current_caps(pad_video);
    if (caps) {
        const GstStructure *s = gst_caps_get_structure(caps, 0);
        gst_structure_get_int(s, "width", &larg);
        gst_structure_get_int(s, "height", &alt);
        gst_caps_unref(caps);
    }
    char rtt[32] = "-";
    if (rtt_ms >= 0) snprintf(rtt, sizeof rtt, "%.1f ms", rtt_ms);
    avisar("estado=%s fps=%.1f resolucao=%dx%d rtt=%s audio=%d rtcp=%d", n ? "recebendo" : "aguardando",
           fps, larg, alt, rtt, g_atomic_int_get(&pacotes_audio),
           g_atomic_int_get(&relatorios_rtcp));
    return TRUE;
}

static gboolean fim_do_teste(gpointer d)
{
    double s = instante_primeiro_quadro ? (g_get_monotonic_time() - instante_primeiro_quadro) / 1e6 : 0;
    printf("RESULTADO quadros=%d segundos=%.1f fps_medio=%.1f audio=%d\n", g_atomic_int_get(&quadros_total),
           s, s > 0 ? g_atomic_int_get(&quadros_total) / s : 0, g_atomic_int_get(&pacotes_audio));
    sair(quadros_total && pacotes_audio ? 0 : 3);
    return FALSE;
}

static int porta_de(const char *nome)
{
    GstElement *e = gst_bin_get_by_name(GST_BIN(fluxo), nome);
    int porta = 0;
    g_object_get(e, "port", &porta, NULL);
    gst_object_unref(e);
    return porta;
}

static guint temporizador;

int iniciar_espectador(const char *endereco, const char *sala)
{
    char *desc = g_strdup_printf(
        "rtpbin name=rb latency=100 do-lost=true "
        "udpsrc name=porta_0 port=0 buffer-size=2097152 caps=\"application/x-rtp,media=video,"
        "clock-rate=90000,encoding-name=H264,payload=96\" ! rb.recv_rtp_sink_0 "
        "udpsrc name=porta_1 port=0 caps=\"application/x-rtcp\" ! rb.recv_rtcp_sink_0 "
        "udpsrc name=porta_2 port=0 caps=\"application/x-rtp,media=audio,clock-rate=48000,"
        "encoding-name=OPUS,payload=97\" ! rb.recv_rtp_sink_1 "
        "udpsrc name=porta_3 port=0 caps=\"application/x-rtcp\" ! rb.recv_rtcp_sink_1 "
        "rb. ! rtph264depay ! h264parse ! avdec_h264 ! identity name=cont_video ! videoconvert ! %s "
        "rb. ! rtpopusdepay ! opusdec plc=true ! identity name=cont_audio ! audioconvert ! audioresample ! %s",
        modo_teste ? "fakesink sync=true async=false"
        : janela_video ? "d3d11videosink name=tela" : "autovideosink",
        modo_teste ? "fakesink sync=true async=false" : "autoaudiosink");
    int ok = criar_fluxo(desc);
    g_free(desc);
    if (!ok) return 0;
    pad_video = observar("cont_video", contar_quadro);
    gst_object_unref(observar("cont_audio", contar_audio));
    gst_object_unref(observar("porta_1", contar_rtcp));
    /* as portas são escolhidas pelo sistema, então vários espectadores cabem na mesma máquina */
    if (gst_element_set_state(fluxo, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
        avisar("Não foi possível iniciar a reprodução.");
        return 0;
    }
    if (!conectar(endereco, espectador_recebe)) return 0;
    instante_entrada = g_get_monotonic_time();
    enviar(servidor, "ENTRAR viewer %s %d %d %d %d", sala, porta_de("porta_0"), porta_de("porta_1"),
           porta_de("porta_2"), porta_de("porta_3"));
    temporizador = g_timeout_add_seconds(2, mostrar_estatisticas, NULL);
    return 1;
}

static void ignorar(Conexao *c) {}

void parar_sessao(void)
{
    if (temporizador) g_source_remove(temporizador);
    temporizador = 0;
    if (servidor) {
        servidor->ao_fechar = ignorar; /* o fim da leitura libera a conexão */
        g_socket_shutdown(g_socket_connection_get_socket(servidor->soquete), TRUE, TRUE, NULL);
        servidor = NULL;
    }
    if (pad_video) gst_object_unref(pad_video);
    pad_video = NULL;
    if (fluxo) {
        GstBus *bus = gst_element_get_bus(fluxo);
        gst_bus_remove_watch(bus);
        gst_object_unref(bus);
        gst_element_set_state(fluxo, GST_STATE_NULL); /* libera tela e microfone (RNF-03) */
        gst_object_unref(fluxo);
        fluxo = NULL;
    }
    if (destinos) g_hash_table_destroy(destinos);
    destinos = NULL;
    espectadores = 0;
    rtt_ms = -1;
    instante_primeiro_quadro = 0;
    quadros = quadros_total = pacotes_audio = relatorios_rtcp = 0;
}

static void ao_interromper(int sinal) { interrompido = 1; }

static gboolean checar_interrupcao(gpointer d)
{
    if (interrompido) g_main_loop_quit(laco);
    return TRUE;
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    gst_init(&argc, &argv);
    laco = g_main_loop_new(NULL, FALSE);
    signal(SIGINT, ao_interromper);
    signal(SIGTERM, ao_interromper);
    g_timeout_add(200, checar_interrupcao, NULL);

    const char *modo = argc > 1 ? argv[1] : "janela";
    int porta = argc > 2 ? atoi(argv[2]) : PORTA_PADRAO;
    if (!strcmp(modo, "janela")) {
        codigo_saida = rodar_janela();
    } else if (!strcmp(modo, "servidor")) {
        if (!iniciar_servidor(porta)) return 1;
        g_main_loop_run(laco);
    } else if (!strcmp(modo, "transmitir") && argc >= 4) {
        modo_teste = argc > 4 && !strcmp(argv[4], "--teste");
        if (!iniciar_transmissor(argv[2], argv[3])) return 1;
        g_main_loop_run(laco);
    } else if (!strcmp(modo, "assistir") && argc >= 4) {
        modo_teste = argc > 4 && !strcmp(argv[4], "--teste");
        if (!iniciar_espectador(argv[2], argv[3])) return 1;
        if (modo_teste) g_timeout_add_seconds(argc > 5 ? atoi(argv[5]) : 15, fim_do_teste, NULL);
        g_main_loop_run(laco);
    } else {
        fprintf(stderr, "Uso:\n  streamsala                      (abre a janela)\n"
                        "  streamsala servidor [porta]\n"
                        "  streamsala transmitir <ip[:porta]> <sala> [--teste]\n"
                        "  streamsala assistir   <ip[:porta]> <sala> [--teste [segundos]]\n");
        return 64;
    }
    parar_sessao();
    return codigo_saida;
}
