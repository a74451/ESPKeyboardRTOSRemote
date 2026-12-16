#!/usr/bin/env python3
# =============================================================
#  agent.py  —  Agente de Clipboard do ESPKey (Fase 2, texto)
# -------------------------------------------------------------
#  Sincroniza o clipboard local com o ESP local pela porta serial.
#  O que voce copia (Ctrl+C) num PC vai pelo ESP-NOW ate o outro
#  ESP, cujo agente escreve no clipboard de la (Ctrl+V normal).
#
#  Uso:
#    python agent.py            (auto-detecta a porta pelo VID)
#    python agent.py COM5       (porta explicita - Windows)
#    python agent.py /dev/ttyACM0   (porta explicita - Linux/Mac)
#
#  Requer:  pip install pyserial pyperclip
#  (No Linux o pyperclip precisa de 'xclip' ou 'xsel' instalado.)
# =============================================================

import sys
import time
import serial
import serial.tools.list_ports
import pyperclip

BAUD = 115200
ESPRESSIF_VID = 0x303A   # VID dos chips ESP32-S3 (USB nativo)
POLL_INTERVAL = 0.25     # segundos entre verificacoes do clipboard
CLIP_PREFIX = "CLIP:"    # prefixo que o firmware usa no texto recebido


def encontrar_porta():
    """Auto-detecta a porta serial de um ESP pelo VID da Espressif."""
    for p in serial.tools.list_ports.comports():
        if p.vid == ESPRESSIF_VID:
            return p.device
    return None


def resolver_porta():
    """Porta explicita (argumento) tem prioridade; senao auto-detecta."""
    if len(sys.argv) > 1:
        return sys.argv[1]
    return encontrar_porta()


def main():
    porta = resolver_porta()
    if not porta:
        print("[ERRO] Nenhum ESP encontrado (VID 303A) e nenhuma porta informada.")
        print("       Rode:  python agent.py COMx   (ou /dev/ttyACMx)")
        sys.exit(1)

    print(f"[INFO] Conectando em {porta} @ {BAUD}...")
    try:
        ser = serial.Serial(porta, BAUD, timeout=0.1)
    except Exception as e:
        print(f"[ERRO] Nao foi possivel abrir {porta}: {e}")
        sys.exit(1)

    time.sleep(2)  # deixa a porta assentar apos abrir
    print("[INFO] Conectado. Sincronizando clipboard. Ctrl+C para sair.")

    # Estado do anti-loop:
    #  - ultimo_local: ultimo conteudo que vimos no clipboard local
    #  - ultimo_escrito: ultimo conteudo que NOS escrevemos no clipboard
    #    (para nao reenviar o que acabamos de receber)
    try:
        ultimo_local = pyperclip.paste()
    except Exception:
        ultimo_local = ""
    ultimo_escrito = None
    ultima_verificacao = 0.0
    rx_buffer = ""

    while True:
        # ---------- 1. RECEBER DO ESP (le a serial) ----------
        try:
            dados = ser.read(4096)
        except Exception as e:
            print(f"[ERRO] Leitura serial falhou: {e}")
            break

        if dados:
            rx_buffer += dados.decode("utf-8", errors="replace")
            # Processa linhas completas
            while "\n" in rx_buffer:
                linha, rx_buffer = rx_buffer.split("\n", 1)
                linha = linha.strip("\r")
                if linha.startswith(CLIP_PREFIX):
                    # Formato: CLIP:<seq>:<texto>
                    resto = linha[len(CLIP_PREFIX):]
                    partes = resto.split(":", 1)
                    if len(partes) == 2:
                        texto = partes[1]
                        # Escreve no clipboard local e marca como "nosso"
                        try:
                            pyperclip.copy(texto)
                            ultimo_escrito = texto
                            ultimo_local = texto  # evita re-deteccao no proximo poll
                            print(f"[RECV] {len(texto)} chars -> clipboard local")
                        except Exception as e:
                            print(f"[ERRO] Nao consegui escrever no clipboard: {e}")

        # ---------- 2. VIGIAR O CLIPBOARD LOCAL ----------
        agora = time.time()
        if agora - ultima_verificacao >= POLL_INTERVAL:
            ultima_verificacao = agora
            try:
                atual = pyperclip.paste()
            except Exception:
                atual = ultimo_local

            if atual != ultimo_local:
                ultimo_local = atual
                # Anti-loop: so envia se o novo conteudo NAO foi algo que
                # nos mesmos acabamos de escrever (veio de fora).
                if atual != ultimo_escrito and atual.strip() != "":
                    try:
                        # Remove quebras internas para nao confundir o
                        # protocolo de linha do ESP (uma linha = um envio).
                        payload = atual.replace("\r", " ").replace("\n", " ")
                        ser.write((payload + "\n").encode("utf-8"))
                        print(f"[SEND] {len(atual)} chars -> ESP")
                    except Exception as e:
                        print(f"[ERRO] Envio serial falhou: {e}")

        time.sleep(0.02)  # respiro para nao fritar a CPU

    ser.close()
    print("[INFO] Encerrado.")


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        print("\n[INFO] Interrompido pelo usuario.")