#!/usr/bin/env python3
# =============================================================
#  agent.py  —  Agente de Clipboard do ESPKey (ponte v2)
# -------------------------------------------------------------
#  Sincroniza o clipboard deste PC com o ESP ligado na USB. O ESP
#  leva o texto pelo ESP-NOW (criptografado, pareado) ate o outro ESP,
#  cujo agente escreve no clipboard de la. Funciona nos dois sentidos.
#
#  Uso:
#    python agent.py              (acha a porta sozinho pelo VID da Espressif)
#    python agent.py COM5         (porta explicita - Windows)
#    python agent.py /dev/ttyACM0 (porta explicita - Linux/Mac)
#
#  Requer:  pip install pyserial pyperclip
#  (No Linux o pyperclip precisa de 'xclip' ou 'xsel'.)
#
#  Protocolo com o ESP (uma linha por mensagem; o texto vai em base64,
#  entao quebras de linha, acentos e simbolos chegam intactos):
#    agente -> ESP:  PING  |  SEND <base64>
#    ESP -> agente:  PONG v2 paired=<0|1> code=<nnnn>  |  RECV <id> <base64>
#                    SENT <id> OK|FAIL  |  ERR <motivo>  |  INFO <texto>
# =============================================================

import base64
import hashlib
import sys
import time

import serial
import serial.tools.list_ports
import pyperclip

BAUD = 115200
ESPRESSIF_VID = 0x303A        # ESP32-S3 com USB nativo
POLL_INTERVAL = 0.3           # segundos entre olhadas no clipboard
PING_INTERVAL = 3.0           # mantem o "PC agent: ON" na tela do ESP
RECONNECT_WAIT = 2.0          # espera antes de tentar a porta de novo
MAX_BYTES = 16384             # limite do ESP (texto em UTF-8)


def log(msg):
    print(time.strftime("%H:%M:%S"), msg, flush=True)


def digest(texto):
    return hashlib.sha256(texto.encode("utf-8", errors="replace")).hexdigest()


def achar_porta():
    if len(sys.argv) > 1:
        return sys.argv[1]
    for p in serial.tools.list_ports.comports():
        if p.vid == ESPRESSIF_VID:
            return p.device
    return None


def ler_clipboard():
    try:
        texto = pyperclip.paste()
        return texto if isinstance(texto, str) else ""
    except Exception:
        return None  # clipboard ocupado por outro programa: tenta na proxima volta


class Agente:
    def __init__(self):
        self.ultimo_visto = digest(ler_clipboard() or "")   # nao envia o que ja estava la ao iniciar
        self.ultimo_recebido = None                          # o que NOS escrevemos (nao devolver)
        self.avisou_par = False
        self.avisou_ok = False

    def sessao(self, ser):
        """Uma conexao com o ESP. Sai (com excecao) quando a porta cai."""
        rx = b""
        ultima_olhada = 0.0
        ultimo_ping = 0.0
        while True:
            # ---------- 1. o que o ESP mandou ----------
            dados = ser.read(4096)
            if dados:
                rx += dados
                while b"\n" in rx:
                    linha, rx = rx.split(b"\n", 1)
                    self.tratar_linha(linha.decode("utf-8", errors="replace").strip())

            agora = time.time()
            if agora - ultimo_ping >= PING_INTERVAL:
                ultimo_ping = agora
                ser.write(b"PING\n")

            # ---------- 2. o clipboard deste PC mudou? ----------
            if agora - ultima_olhada >= POLL_INTERVAL:
                ultima_olhada = agora
                texto = ler_clipboard()
                if texto is not None:
                    h = digest(texto)
                    if h != self.ultimo_visto:
                        self.ultimo_visto = h
                        if h != self.ultimo_recebido and texto != "":
                            self.enviar(ser, texto)

            time.sleep(0.02)

    def enviar(self, ser, texto):
        bruto = texto.encode("utf-8", errors="replace")
        if len(bruto) > MAX_BYTES:
            log(f"[AVISO] Texto grande demais ({len(bruto)} bytes; limite {MAX_BYTES}). Nao enviado.")
            return
        ser.write(b"SEND " + base64.b64encode(bruto) + b"\n")
        log(f"[ENVIO] {len(texto)} caracteres -> ESP")

    def tratar_linha(self, linha):
        if linha.startswith("RECV "):
            partes = linha.split(" ", 2)
            if len(partes) != 3:
                return
            try:
                texto = base64.b64decode(partes[2]).decode("utf-8", errors="replace")
            except Exception:
                log("[ERRO] Mensagem recebida corrompida")
                return
            try:
                pyperclip.copy(texto)
                h = digest(texto)
                self.ultimo_recebido = h
                self.ultimo_visto = h   # nao reenviar o que acabou de chegar
                log(f"[RECEBIDO] {len(texto)} caracteres -> clipboard")
            except Exception as e:
                log(f"[ERRO] Nao consegui escrever no clipboard: {e}")
        elif linha.startswith("SENT ") and linha.endswith("FAIL"):
            log("[FALHOU] O outro ESP nao confirmou (desligado, longe ou sem parear?)")
        elif linha.startswith("PONG"):
            if "paired=0" in linha and not self.avisou_par:
                log("[AVISO] ESP sem par. Nos DOIS ESPs: segure o botao ate aparecer [ PAIR ] e solte.")
                self.avisou_par = True
            elif "paired=1" in linha and not self.avisou_ok:
                code = linha.split("code=")[-1] if "code=" in linha else "?"
                log(f"[OK] Pareado (codigo {code}). Copie algo para enviar.")
                self.avisou_ok = True
        elif linha.startswith("INFO paired"):
            self.avisou_par = False
            self.avisou_ok = False   # o proximo PONG mostra o codigo novo
            log(f"[ESP] {linha[5:]}")
        elif linha.startswith("ERR ") or linha.startswith("INFO "):
            log(f"[ESP] {linha}")


def main():
    agente = Agente()
    log("Agente de clipboard do ESPKey (v2). Ctrl+C para sair.")
    avisou_sem_porta = False
    while True:
        porta = achar_porta()
        if not porta:
            if not avisou_sem_porta:
                log("[ESPERANDO] Nenhum ESP encontrado (VID 303A). Ligue o ESP no modo Clipboard.")
                avisou_sem_porta = True
            time.sleep(RECONNECT_WAIT)
            continue
        avisou_sem_porta = False
        try:
            with serial.Serial(porta, BAUD, timeout=0.05) as ser:
                log(f"[CONECTADO] {porta}")
                agente.avisou_par = agente.avisou_ok = False
                agente.sessao(ser)
        except (serial.SerialException, OSError) as e:
            log(f"[DESCONECTADO] {porta}: {e}. Tentando de novo...")
            time.sleep(RECONNECT_WAIT)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        print("\nEncerrado pelo usuario.")
