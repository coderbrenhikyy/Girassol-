"""
Servidor HTTP + Ponte IPC para o nucleo C++20 (aether_sim), treinador LoRA/DoRA
e interface Web (web/index.html). Usa apenas biblioteca padrao Python.
"""

from __future__ import annotations

import argparse
import json
import os
import subprocess
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from typing import Dict

from aether_ai.lora_dora import AdapterConfig, CognitiveAdapterTrainer


class SimulationBridge:
    def __init__(self, binary_path: str):
        self.lock = threading.Lock()
        self.proc = subprocess.Popen(
            [binary_path, "--ipc"],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            text=True,
            bufsize=1,
        )
        self.trainer = CognitiveAdapterTrainer(seed=42)

    def send_command(self, cmd_line: str) -> Dict:
        with self.lock:
            assert self.proc.stdin is not None and self.proc.stdout is not None
            self.proc.stdin.write(cmd_line.strip() + "\n")
            self.proc.stdin.flush()
            raw = self.proc.stdout.readline()
            if not raw:
                raise RuntimeError("Processo C++ aether_sim encerrou inesperadamente.")
            snapshot = json.loads(raw)
            self.trainer.ingest_world_snapshot(snapshot)
            snapshot["peft_status"] = self.trainer.report_to_dict()
            return snapshot

    def close(self) -> None:
        with self.lock:
            if self.proc.poll() is None and self.proc.stdin is not None:
                self.proc.stdin.write("QUIT\n")
                self.proc.stdin.flush()
                self.proc.terminate()


def make_handler(bridge: SimulationBridge, web_root: Path):
    class Handler(BaseHTTPRequestHandler):
        def _send_json(self, payload: Dict, status: int = 200) -> None:
            data = json.dumps(payload, ensure_ascii=False).encode("utf-8")
            self.send_response(status)
            self.send_header("Content-Type", "application/json; charset=utf-8")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)

        def log_message(self, format: str, *args) -> None:
            return  # Silencia logs ruidosos de polling

        def do_GET(self) -> None:
            if self.path == "/" or self.path == "/index.html":
                html_path = web_root / "index.html"
                content = html_path.read_bytes()
                self.send_response(200)
                self.send_header("Content-Type", "text/html; charset=utf-8")
                self.send_header("Content-Length", str(len(content)))
                self.end_headers()
                self.wfile.write(content)
            elif self.path == "/api/state":
                self._send_json(bridge.send_command("STATE"))
            else:
                self._send_json({"error": "not_found"}, 404)

        def do_POST(self) -> None:
            length = int(self.headers.get("Content-Length", "0"))
            body = json.loads(self.rfile.read(length).decode("utf-8")) if length > 0 else {}

            if self.path == "/api/step":
                ticks = int(body.get("ticks", 1))
                self._send_json(bridge.send_command(f"STEP {ticks} 1.0"))
            elif self.path == "/api/perturb":
                ptype = str(body.get("type", "EARTHQUAKE"))
                x = int(body.get("x", 6))
                y = int(body.get("y", 6))
                self._send_json(bridge.send_command(f"PERTURB {ptype} {x} {y}"))
            elif self.path == "/api/chat":
                target = str(body.get("target", "Aether-01")).replace(" ", "_")
                msg = str(body.get("message", "")).replace("\n", " ")
                self._send_json(bridge.send_command(f"CHAT {target} {msg}"))
            elif self.path == "/api/train":
                cfg = AdapterConfig(
                    mode=str(body.get("mode", "DoRA")),
                    rank=int(body.get("rank", 8)),
                    alpha=float(body.get("alpha", 16.0)),
                    learning_rate=float(body.get("learning_rate", 0.015)),
                    epochs=int(body.get("epochs", 15)),
                )
                report = bridge.trainer.train(cfg)
                snap = bridge.send_command(f"ADAPTER {report.adapter_name} {report.precision_boost}")
                self._send_json(snap)
            elif self.path == "/api/reset":
                self._send_json(bridge.send_command("RESET"))
            else:
                self._send_json({"error": "unknown_endpoint"}, 404)

    return Handler


def main() -> None:
    parser = argparse.ArgumentParser(description="Servidor Aether-World")
    parser.add_argument("--binary", default="./build/aether_sim", help="Caminho para o binario C++ aether_sim")
    parser.add_argument("--port", type=int, default=8080, help="Porta HTTP")
    args = parser.parse_args()

    repo_root = Path(__file__).resolve().parent.parent
    web_root = repo_root / "web"

    if not os.path.exists(args.binary):
        raise FileNotFoundError(f"Binario C++ nao encontrado em {args.binary}. Compile com CMake primeiro.")

    bridge = SimulationBridge(args.binary)
    server = ThreadingHTTPServer(("127.0.0.1", args.port), make_handler(bridge, web_root))
    print(f"[AETHER-WORLD] Servidor ativo em http://127.0.0.1:{args.port}")
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\nEncerrando servidor Aether-World...")
    finally:
        bridge.close()
        server.server_close()


if __name__ == "__main__":
    main()
