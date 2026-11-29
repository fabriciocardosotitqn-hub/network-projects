#include <WiFi.h>
#include <WebServer.h>
#include <LittleFS.h>


const char* ssid = "";
const char* password = "";

WebServer server(80);
const char* chatFile = "/chat.txt";

// Página Web (HTML + CSS Dark Mode + JavaScript)
const char index_html[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="pt-BR">
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1.0">
  <title>Chat Local</title>
  <style>
    :root {
      --bg-color: #121212;
      --panel-color: #1e1e1e;
      --accent-color: #00e676;
      --danger-color: #ff5252;
      --save-color: #2979ff;
      --text-color: #e0e0e0;
      --border-color: #333333;
    }
    * { box-sizing: border-box; margin: 0; padding: 0; font-family: 'Segoe UI', Tahoma, Geneva, Verdana, sans-serif; }
    body { background-color: var(--bg-color); color: var(--text-color); display: flex; justify-content: center; align-items: center; height: 100vh; padding: 15px; }
    .container { width: 100%; max-width: 600px; background-color: var(--panel-color); border-radius: 12px; border: 1px solid var(--border-color); display: flex; flex-direction: column; height: 85vh; overflow: hidden; box-shadow: 0 8px 24px rgba(0,0,0,0.5); }
    .header { padding: 15px 20px; border-bottom: 1px solid var(--border-color); display: flex; justify-content: space-between; align-items: center; background-color: #181818; }
    .header h2 { font-size: 1.1rem; color: var(--accent-color); }
    .actions { display: flex; gap: 8px; }
    button { border: none; padding: 8px 12px; border-radius: 6px; cursor: pointer; font-weight: 600; font-size: 0.85rem; transition: opacity 0.2s; }
    button:hover { opacity: 0.85; }
    .btn-save { background-color: var(--save-color); color: white; }
    .btn-clear { background-color: var(--danger-color); color: white; }
    .btn-send { background-color: var(--accent-color); color: #000; padding: 10px 18px; }
    #chat-box { flex: 1; padding: 15px; overflow-y: auto; display: flex; flex-direction: column; gap: 10px; }
    .msg { background-color: #2a2a2a; padding: 10px 14px; border-radius: 8px; border-left: 3px solid var(--accent-color); word-wrap: break-word; font-size: 0.95rem; line-height: 1.4; }
    .msg-meta { font-size: 0.75rem; color: #888; margin-bottom: 4px; }
    .input-area { display: flex; gap: 10px; padding: 15px; border-top: 1px solid var(--border-color); background-color: #181818; }
    input[type="text"] { background-color: #2c2c2c; border: 1px solid var(--border-color); color: var(--text-color); padding: 10px; border-radius: 6px; outline: none; }
    #user-input { width: 110px; }
    #msg-input { flex: 1; }
    input[type="text"]:focus { border-color: var(--accent-color); }
  </style>
</head>
<body>
  <div class="container">
    <div class="header">
      <h2>ESP32-S3 // Chat Local</h2>
      <div class="actions">
        <button class="btn-save" onclick="salvarChat()">Salvar (.txt)</button>
        <button class="btn-clear" onclick="apagarChat()">Apagar</button>
      </div>
    </div>
    <div id="chat-box"></div>
    <div class="input-area">
      <input type="text" id="user-input" placeholder="Nome" value="User">
      <input type="text" id="msg-input" placeholder="Digite sua mensagem..." onkeypress="if(event.key==='Enter') enviarMensagem()">
      <button class="btn-send" onclick="enviarMensagem()">Enviar</button>
    </div>
  </div>

  <script>
    const chatBox = document.getElementById('chat-box');

    // Carrega o histórico do ESP32
    async function carregarMensagens() {
      try {
        const res = await fetch('/messages');
        const text = await res.text();
        chatBox.innerHTML = '';
        if (!text.trim()) return;
        
        const linhas = text.trim().split('\n');
        linhas.forEach(linha => {
          const div = document.createElement('div');
          div.className = 'msg';
          div.textContent = linha;
          chatBox.appendChild(div);
        });
        chatBox.scrollTop = chatBox.scrollHeight;
      } catch (e) { console.error("Erro ao carregar:", e); }
    }

    // Envia nova mensagem para o ESP32
    async function enviarMensagem() {
      const user = document.getElementById('user-input').value.trim() || 'Anônimo';
      const msgInput = document.getElementById('msg-input');
      const msg = msgInput.value.trim();
      if (!msg) return;

      const hora = new Date().toLocaleTimeString([], {hour: '2-digit', minute:'2-digit'});
      const textoFormatado = `[${hora}] ${user}: ${msg}`;

      await fetch('/send', {
        method: 'POST',
        headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
        body: 'msg=' + encodeURIComponent(textoFormatado)
      });

      msgInput.value = '';
      carregarMensagens();
    }

    // Baixa o arquivo de chat para o dispositivo do usuário
    function salvarChat() {
      window.location.href = '/download';
    }

    // Apaga o histórico no ESP32
    async function apagarChat() {
      if (!confirm("Tem certeza que deseja apagar todo o histórico do chat?")) return;
      await fetch('/clear', { method: 'POST' });
      carregarMensagens();
    }

    // Atualiza o chat a cada 2.5 segundos para sincronizar outros dispositivos na rede
    setInterval(carregarMensagens, 2500);
    carregarMensagens();
  </script>
</body>
</html>
)rawliteral";

// Rota principal: entrega o painel HTML
void handleRoot() {
  server.send(200, "text/html", index_html);
}

// Rota para ler as mensagens salvas na Flash
void handleMessages() {
  if (!LittleFS.exists(chatFile)) {
    server.send(200, "text/plain", "");
    return;
  }
  File file = LittleFS.open(chatFile, "r");
  if (!file) {
    server.send(500, "text/plain", "Erro ao ler arquivo");
    return;
  }
  String content = file.readString();
  file.close();
  server.send(200, "text/plain", content);
}

// Rota para receber e gravar uma nova mensagem
void handleSend() {
  if (server.hasArg("msg")) {
    String msg = server.arg("msg");
    File file = LittleFS.open(chatFile, "a"); // Modo 'a' (append) adiciona ao final
    if (file) {
      file.println(msg);
      file.close();
    }
    server.send(200, "text/plain", "OK");
  } else {
    server.send(400, "text/plain", "Mensagem vazia");
  }
}

// Rota para fazer download do arquivo .txt (Botão Salvar)
void handleDownload() {
  if (!LittleFS.exists(chatFile)) {
    server.send(200, "text/plain", "Chat vazio.");
    return;
  }
  File file = LittleFS.open(chatFile, "r");
  server.sendHeader("Content-Disposition", "attachment; filename=historico_chat_esp32.txt");
  server.streamFile(file, "text/plain");
  file.close();
}

// Rota para apagar o histórico (Botão Apagar)
void handleClear() {
  if (LittleFS.exists(chatFile)) {
    LittleFS.remove(chatFile);
  }
  server.send(200, "text/plain", "Chat apagado");
}

void setup() {
  Serial.begin(115200);

  // Inicializa o sistema de arquivos LittleFS (formata automaticamente se falhar na primeira vez)
  if (!LittleFS.begin(true)) {
    Serial.println("Falha ao montar LittleFS!");
    return;
  }

  // Conecta ao Wi-Fi
  WiFi.begin(ssid, password);
  Serial.print("Conectando ao Wi-Fi");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  
  Serial.println("\nConectado!");
  Serial.print("Acesse o painel em: http://");
  Serial.println(WiFi.localIP());

  // Configura as rotas do servidor
  server.on("/", HTTP_GET, handleRoot);
  server.on("/messages", HTTP_GET, handleMessages);
  server.on("/send", HTTP_POST, handleSend);
  server.on("/download", HTTP_GET, handleDownload);
  server.on("/clear", HTTP_POST, handleClear);

  server.begin();
}

void loop() {
  server.handleClient();
}
