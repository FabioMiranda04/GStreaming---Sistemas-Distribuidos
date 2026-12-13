/* Janela do StreamSala (Win32): vídeo em cima, painel de controles embaixo. */
#define UNICODE
#define _UNICODE
#include <windows.h>

#include "nucleo.h"
#include <string.h>

enum { ID_SERVIDOR = 100, ID_SALA, ID_TELA, ID_QUALIDADE, ID_TRANSMITIR, ID_ASSISTIR, ID_MIC, ID_ENCERRAR };
enum { PARADO, TRANSMITINDO, ASSISTINDO };

#define ALTURA_PAINEL 176
#define COR_PAINEL RGB(35, 36, 40)
#define COR_CAMPO RGB(30, 31, 34)
#define COR_TEXTO RGB(219, 222, 225)

static HWND janela, video, rot_servidor, rot_sala, rot_tela, rot_qualidade, servidor_ed, sala_ed,
    tela_cb, qualidade_cb, transmitir_bt, assistir_bt, mic_bt, encerrar_bt, estado_tx;
static HBRUSH pincel_painel, pincel_campo;
static HFONT fonte;
static int estado = PARADO, mic_mudo, servidor_local;

static void texto(HWND h, const char *utf8)
{
    wchar_t *w = (wchar_t *)g_utf8_to_utf16(utf8, -1, NULL, NULL, NULL);
    if (w) SetWindowTextW(h, w);
    g_free(w);
}

static void mostrar_aviso(const char *t) { texto(estado_tx, t); }

static void atualizar_controles(void)
{
    int parado = estado == PARADO;
    EnableWindow(servidor_ed, parado);
    EnableWindow(sala_ed, parado);
    EnableWindow(tela_cb, parado);
    EnableWindow(qualidade_cb, estado != ASSISTINDO); /* a qualidade é de quem transmite */
    ShowWindow(transmitir_bt, parado ? SW_SHOW : SW_HIDE);
    ShowWindow(assistir_bt, parado ? SW_SHOW : SW_HIDE);
    ShowWindow(mic_bt, estado == TRANSMITINDO ? SW_SHOW : SW_HIDE);
    ShowWindow(encerrar_bt, parado ? SW_HIDE : SW_SHOW);
    texto(mic_bt, mic_mudo ? "Ativar microfone" : "Mutar microfone");
    InvalidateRect(video, NULL, TRUE);
}

static void sessao_encerrada(void)
{
    estado = PARADO;
    atualizar_controles();
}

static void comecar(int papel)
{
    wchar_t w[2][64];
    GetWindowTextW(servidor_ed, w[0], 64);
    GetWindowTextW(sala_ed, w[1], 64);
    char *endereco = g_strstrip(g_utf16_to_utf8((gunichar2 *)w[0], -1, NULL, NULL, NULL));
    char *sala = g_strstrip(g_utf16_to_utf8((gunichar2 *)w[1], -1, NULL, NULL, NULL));

    if (!*endereco || !*sala || strpbrk(sala, " \t\r\n")) {
        mostrar_aviso("Informe o servidor e um código de sala sem espaços.");
    } else {
        /* quem transmite neste computador já ganha o servidor junto, sem outra janela */
        if (papel == TRANSMITINDO && !servidor_local &&
            (!strcmp(endereco, "127.0.0.1") || !strcmp(endereco, "localhost")))
            servidor_local = iniciar_servidor(PORTA_PADRAO); /* se falhar, já existe um rodando */

        definir_monitor((int)SendMessageW(tela_cb, CB_GETCURSEL, 0, 0));
        mic_mudo = 0;
        definir_mudo(0);
        estado = papel;
        atualizar_controles();
        mostrar_aviso("Conectando...");
        int ok = papel == TRANSMITINDO ? iniciar_transmissor(endereco, sala) : iniciar_espectador(endereco, sala);
        if (!ok) {
            parar_sessao();
            sessao_encerrada();
        }
    }
    g_free(endereco);
    g_free(sala);
}

static HWND criar(const wchar_t *classe, const char *rotulo, DWORD estilo, int id)
{
    HWND h = CreateWindowW(classe, L"", WS_CHILD | WS_VISIBLE | estilo, 0, 0, 10, 10, janela,
                           (HMENU)(INT_PTR)id, GetModuleHandleW(NULL), NULL);
    SendMessageW(h, WM_SETFONT, (WPARAM)fonte, TRUE);
    texto(h, rotulo);
    return h;
}

static void criar_controles(void)
{
    video = criar(L"STATIC", "", 0, 0);
    rot_servidor = criar(L"STATIC", "SERVIDOR (IP)", 0, 0);
    servidor_ed = criar(L"EDIT", "127.0.0.1", WS_TABSTOP | ES_AUTOHSCROLL, ID_SERVIDOR);
    rot_sala = criar(L"STATIC", "SALA", 0, 0);
    sala_ed = criar(L"EDIT", "sala-demo", WS_TABSTOP | ES_AUTOHSCROLL, ID_SALA);
    SendMessageW(sala_ed, EM_SETLIMITTEXT, 32, 0);
    rot_tela = criar(L"STATIC", "TELA", 0, 0);
    tela_cb = criar(L"COMBOBOX", "", WS_TABSTOP | CBS_DROPDOWNLIST, ID_TELA);
    for (int i = 0; i < GetSystemMetrics(SM_CMONITORS); i++) {
        wchar_t nome[16];
        wsprintfW(nome, L"Tela %d", i + 1);
        SendMessageW(tela_cb, CB_ADDSTRING, 0, (LPARAM)nome);
    }
    SendMessageW(tela_cb, CB_SETCURSEL, 0, 0);
    rot_qualidade = criar(L"STATIC", "QUALIDADE", 0, 0);
    qualidade_cb = criar(L"COMBOBOX", "", WS_TABSTOP | CBS_DROPDOWNLIST, ID_QUALIDADE);
    const wchar_t *opcoes[] = {L"480p · 30 fps", L"720p · 30 fps", L"1080p · 30 fps"};
    for (int i = 0; i < 3; i++) SendMessageW(qualidade_cb, CB_ADDSTRING, 0, (LPARAM)opcoes[i]);
    SendMessageW(qualidade_cb, CB_SETCURSEL, 1, 0);
    transmitir_bt = criar(L"BUTTON", "Transmitir tela", WS_TABSTOP | BS_OWNERDRAW, ID_TRANSMITIR);
    assistir_bt = criar(L"BUTTON", "Assistir", WS_TABSTOP | BS_OWNERDRAW, ID_ASSISTIR);
    mic_bt = criar(L"BUTTON", "Mutar microfone", WS_TABSTOP | BS_OWNERDRAW, ID_MIC);
    encerrar_bt = criar(L"BUTTON", "Encerrar", WS_TABSTOP | BS_OWNERDRAW, ID_ENCERRAR);
    estado_tx = criar(L"STATIC", "Pronto para começar.", SS_CENTER, 0);
}

static void arrumar(int largura, int altura)
{
    int topo = altura - ALTURA_PAINEL, col = (largura - 60) / 4;
    MoveWindow(video, 0, 0, largura, topo, TRUE);
    HWND rotulos[] = {rot_servidor, rot_sala, rot_tela, rot_qualidade};
    HWND campos[] = {servidor_ed, sala_ed, tela_cb, qualidade_cb};
    for (int i = 0; i < 4; i++) {
        int x = 12 + i * (col + 12);
        MoveWindow(rotulos[i], x, topo + 12, col, 18, TRUE);
        MoveWindow(campos[i], x, topo + 34, col, i < 2 ? 28 : 160, TRUE); /* combo: altura inclui a lista */
    }
    int meio = largura / 2, y = topo + 82;
    MoveWindow(transmitir_bt, meio - 206, y, 200, 44, TRUE);
    MoveWindow(assistir_bt, meio + 6, y, 200, 44, TRUE);
    MoveWindow(mic_bt, meio - 206, y, 200, 44, TRUE);
    MoveWindow(encerrar_bt, meio + 6, y, 200, 44, TRUE);
    MoveWindow(estado_tx, 12, topo + 142, largura - 24, 22, TRUE);
}

static void desenhar_botao(const DRAWITEMSTRUCT *d)
{
    COLORREF cor = d->CtlID == ID_TRANSMITIR ? RGB(88, 101, 242)
                   : d->CtlID == ID_ENCERRAR || (d->CtlID == ID_MIC && mic_mudo) ? RGB(218, 55, 60)
                                                                                 : RGB(78, 80, 88);
    if (d->itemState & ODS_SELECTED)
        cor = RGB(GetRValue(cor) * 8 / 10, GetGValue(cor) * 8 / 10, GetBValue(cor) * 8 / 10);
    FillRect(d->hDC, &d->rcItem, pincel_painel);
    HBRUSH b = CreateSolidBrush(cor);
    HGDIOBJ pincel = SelectObject(d->hDC, b), caneta = SelectObject(d->hDC, GetStockObject(NULL_PEN));
    RoundRect(d->hDC, d->rcItem.left, d->rcItem.top, d->rcItem.right, d->rcItem.bottom, 12, 12);
    SelectObject(d->hDC, pincel);
    SelectObject(d->hDC, caneta);
    DeleteObject(b);
    wchar_t rotulo[64];
    GetWindowTextW(d->hwndItem, rotulo, 64);
    SetBkMode(d->hDC, TRANSPARENT);
    SetTextColor(d->hDC, RGB(255, 255, 255));
    RECT r = d->rcItem;
    DrawTextW(d->hDC, rotulo, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if (d->itemState & ODS_FOCUS) { /* foco visível para quem usa o teclado */
        InflateRect(&r, -4, -4);
        DrawFocusRect(d->hDC, &r);
    }
}

static LRESULT CALLBACK procedimento(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_SIZE:
        arrumar(LOWORD(lp), HIWORD(lp));
        return 0;
    case WM_GETMINMAXINFO:
        ((MINMAXINFO *)lp)->ptMinTrackSize = (POINT){640, 480};
        return 0;
    case WM_TIMER:
        /* integra o laço do GLib (rede e GStreamer) ao laço de mensagens do Windows */
        for (int i = 0; i < 100 && g_main_context_iteration(NULL, FALSE); i++) {}
        return 0;
    case WM_COMMAND:
        if (LOWORD(wp) == ID_TRANSMITIR) comecar(TRANSMITINDO);
        else if (LOWORD(wp) == ID_ASSISTIR) comecar(ASSISTINDO);
        else if (LOWORD(wp) == ID_MIC) {
            mic_mudo = !mic_mudo;
            definir_mudo(mic_mudo);
            atualizar_controles();
            mostrar_aviso(mic_mudo ? "Microfone mutado." : "Microfone ativo.");
        } else if (LOWORD(wp) == ID_ENCERRAR) {
            parar_sessao();
            sessao_encerrada();
            mostrar_aviso("Sessão encerrada.");
        } else if (LOWORD(wp) == ID_QUALIDADE && HIWORD(wp) == CBN_SELCHANGE) {
            definir_qualidade((int)SendMessageW(qualidade_cb, CB_GETCURSEL, 0, 0));
        }
        return 0;
    case WM_DRAWITEM:
        desenhar_botao((const DRAWITEMSTRUCT *)lp);
        return TRUE;
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
        if ((HWND)lp == video) return (LRESULT)GetStockObject(BLACK_BRUSH);
        SetTextColor((HDC)wp, COR_TEXTO);
        /* campos desabilitados chegam como STATIC, mas ficam com o fundo do painel */
        SetBkColor((HDC)wp, msg == WM_CTLCOLORSTATIC ? COR_PAINEL : COR_CAMPO);
        return (LRESULT)(msg == WM_CTLCOLORSTATIC ? pincel_painel : pincel_campo);
    case WM_DESTROY:
        parar_sessao();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

int rodar_janela(void)
{
    SetProcessDPIAware();
    pincel_painel = CreateSolidBrush(COR_PAINEL);
    pincel_campo = CreateSolidBrush(COR_CAMPO);
    fonte = CreateFontW(-15, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                        L"Segoe UI");
    WNDCLASSW classe = {.lpfnWndProc = procedimento, .hInstance = GetModuleHandleW(NULL),
                        .hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW), .hbrBackground = pincel_painel,
                        .lpszClassName = L"StreamSala"};
    RegisterClassW(&classe);
    janela = CreateWindowW(L"StreamSala", L"StreamSala", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT,
                           CW_USEDEFAULT, 1000, 720, NULL, NULL, classe.hInstance, NULL);
    criar_controles();
    RECT r;
    GetClientRect(janela, &r);
    arrumar(r.right, r.bottom);
    janela_video = video;
    ao_avisar = mostrar_aviso;
    ao_encerrar = sessao_encerrada;
    atualizar_controles();
    ShowWindow(janela, SW_SHOW);
    SetTimer(janela, 1, 10, NULL);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (IsDialogMessageW(janela, &msg)) continue; /* Tab navega entre os controles */
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
