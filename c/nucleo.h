/* Funções do núcleo (streamsala.c) usadas pela interface gráfica (janela.c). */
#ifndef NUCLEO_H
#define NUCLEO_H
#include <gio/gio.h>

#define PORTA_PADRAO 5000

/* preenchidos pela janela; ficam NULL no modo de linha de comando */
extern void *janela_video;                    /* HWND onde o vídeo é desenhado */
extern void (*ao_avisar)(const char *texto);  /* mensagens de estado */
extern void (*ao_encerrar)(void);             /* a sessão terminou sozinha */

int iniciar_servidor(int porta);
int iniciar_transmissor(const char *endereco, const char *sala);
int iniciar_espectador(const char *endereco, const char *sala);
void parar_sessao(void);
void definir_mudo(int mudo);
void definir_qualidade(int indice); /* 0 = 480p, 1 = 720p, 2 = 1080p */
void definir_monitor(int indice);

int rodar_janela(void);
#endif
