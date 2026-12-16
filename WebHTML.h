#ifndef WEBHTML_H
#define WEBHTML_H

#include <pgmspace.h>

const char INDEX_HTML[] PROGMEM = R"rawhtml(
<!DOCTYPE html>
<html>
<head>
  <meta charset="utf-8">
  <title>ESP32-S3 Panel</title>
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <link rel="icon" href="data:image/svg+xml,<svg xmlns=%22http://www.w3.org/2000/svg%22 viewBox=%220 0 100 100%22><text y=%22.9em%22 font-size=%2290%22>⚡</text></svg>">
  <link rel="stylesheet" href="/style.css">
</head>
<body>
  <!-- DATALIST PARA SUGESTÕES DE TECLAS NO EDITOR -->
  <datalist id="keys_list">
    <!-- ATALHOS ESPECIAIS DO MOTOR ESPKEY -->
    <option value="ALT:64">
    <option value="ALT:38">
    <option value="HOLD:KEY_W">
    <option value="HOLD:KEY_LEFT_SHIFT">
    <option value="RELEASE:KEY_W">
    <option value="RELEASE:ALL">
    <!-- MODIFICADORES E TECLAS PADRÃO -->
    <option value="KEY_LEFT_CTRL">
    <option value="KEY_LEFT_SHIFT">
    <option value="KEY_LEFT_ALT">
    <option value="KEY_LEFT_GUI">
    <option value="KEY_RIGHT_CTRL">
    <option value="KEY_RIGHT_SHIFT">
    <option value="KEY_RIGHT_ALT">
    <option value="KEY_RIGHT_GUI">
    <option value="KEY_UP_ARROW">
    <option value="KEY_DOWN_ARROW">
    <option value="KEY_LEFT_ARROW">
    <option value="KEY_RIGHT_ARROW">
    <option value="KEY_BACKSPACE">
    <option value="KEY_TAB">
    <option value="KEY_RETURN">
    <option value="KEY_ESC">
    <option value="KEY_INSERT">
    <option value="KEY_DELETE">
    <option value="KEY_PAGE_UP">
    <option value="KEY_PAGE_DOWN">
    <option value="KEY_HOME">
    <option value="KEY_END">
    <option value="KEY_CAPS_LOCK">
    <option value="KEY_F1">
    <option value="KEY_F2">
    <option value="KEY_F3">
    <option value="KEY_F4">
    <option value="KEY_F5">
    <option value="KEY_F6">
    <option value="KEY_F7">
    <option value="KEY_F8">
    <option value="KEY_F9">
    <option value="KEY_F10">
    <option value="KEY_F11">
    <option value="KEY_F12">
  </datalist>

  <div class="container">
    <h2>⚡ ESP32-S3 Control Panel</h2>
    
    <div class="tab-buttons">
      <button class="tab-btn active" onclick="openTab('tab_realtime', this)">Direct Typing</button>
      <button class="tab-btn" onclick="openTab('tab_shortcuts', this)">Saved Shortcuts</button>
      <button class="tab-btn" onclick="openTab('tab_config', this)">Settings</button>
    </div>

    <!-- ABA 1: Roteamento de Entrada em Tempo Real -->
    <div id="tab_realtime" class="tab tab-active">
      <h3>Remote Input Routing</h3>
      <p><b>1. Real-time Input:</b> Forwards characters to your computer instantly as you type.</p>
      <input type="text" id="realtime_input" oninput="sendChar(this)" placeholder="Begin typing here...">
      <br><button onclick="sendEnter()" style="margin-top:10px;">Press ENTER</button>
      <br><br><hr style="border:0; border-top:1px solid #e2e8f0;"><br>
      <p><b>2. Bulk Text Sender:</b> Useful to copy and paste larger strings.</p>
      <textarea id="block_textarea" style="height:100px;" placeholder="Paste bulk text payload here..."></textarea>
      <br><button onclick="sendBlock()" style="margin-top:10px; background:#10b981;">Type Bulk Block</button>
    </div>

    <!-- ABA 2: Atalhos Dinâmicos Gravados -->
    <div id="tab_shortcuts" class="tab">
      <h3>My Shortcuts</h3>
      <p>Tap any macro button below. Grouped items are inside folders.</p>
      <div id="shortcuts_container">
         <p style="color:var(--text-muted);">Fetching shortcuts from ESP32...</p>
      </div>
    </div>

    <!-- ABA 3: Explorador de Árvore Visual e Código Bruto -->
    <div id="tab_config" class="tab">
      <div style="display: flex; justify-content: space-between; align-items: center; margin-bottom: 12px; gap: 8px; flex-wrap: wrap;">
        <h3 style="margin:0;">Shortcut Manager</h3>
        
        <div class="mode-selector">
          <button type="button" id="mode_btn_tree" class="mode-btn active" onclick="setEditorMode('tree')">📁 Tree Explorer</button>
          <button type="button" id="mode_btn_raw" class="mode-btn" onclick="setEditorMode('raw')">📄 Raw JSON</button>
        </div>
      </div>

      <form action="/save" method="POST" onsubmit="return packAndSubmit()">
        <input type="hidden" id="jsonData" name="jsonData">

        <div style="background:#f8fafc; border:1px solid var(--border-color); border-radius:8px; padding:16px; margin-bottom:20px;">
          <h4 style="margin:0 0 12px 0; color:var(--text-dark); font-size:13px; font-weight: bold;">⚙️ Device Settings</h4>
          <div style="display:grid; grid-template-columns: repeat(auto-fit, minmax(180px, 1fr)); gap:16px;">
            
            <!-- Ajuste de Velocidade de digitação via AJAX -->
            <div>
              <label style="font-size:11px; font-weight:bold; color:var(--text-muted); text-transform: uppercase;">Global Typing Speed</label>
              <div style="display:flex; align-items:center; gap:8px; margin-top:6px;">
                <input type="range" name="typingDelay" id="web_typing_delay" min="1" max="50" value="5" oninput="document.getElementById('lbl_web_delay').innerText = this.value + 'ms'" style="flex:1; cursor:pointer;">
                <span id="lbl_web_delay" style="font-size:13px; font-weight:bold; min-width:40px; color:var(--primary);">5ms</span>
              </div>
            </div>

            <!-- Ajuste de rotação via AJAX -->
            <div>
              <label style="font-size:11px; font-weight:bold; color:var(--text-muted); text-transform: uppercase;">Screen Rotation</label>
              <select name="rotation" id="web_rotation" style="margin-top:6px; cursor:pointer;">
                <option value="0">0° (Portrait)</option>
                <option value="1">90° (Landscape)</option>
                <option value="2">180° (Portrait Inv)</option>
                <option value="3">270° (Landscape Inv)</option>
              </select>
            </div>

          </div>
        </div>

        <!-- MODO 1: EXPLORADOR DE ÁRVORE -->
        <div id="tree_explorer_container" style="margin-bottom:15px;">
          <p>Drag elements onto folders or adjust their sequential order. Drop onto the "Root" zone to take them out of folders.</p>
          
          <div class="dropzone-root" ondragover="allowDrop(event)" ondragenter="dragEnter(event)" ondragleave="dragLeave(event)" ondrop="dropOnRoot(event)">
            📁 Root (Drag items here to pull them out of folders)
          </div>

          <div style="display:flex; gap:16px; flex-wrap:wrap; margin-top:10px;">
            <!-- Lado Esquerdo: Árvore de Diretórios -->
            <div style="flex:1; min-width:240px; background:#f8fafc; border:1px solid var(--border-color); border-radius:8px; padding:12px; max-height:420px; overflow-y:auto;">
              <h4 style="margin:0 0 8px 0; color:var(--text-dark); font-size:13px;">Directory Tree</h4>
              <div id="tree_directory_container"></div>
              
              <div style="display:flex; gap:6px; margin-top:15px;">
                <button type="button" onclick="addShortcutFromTree()" style="flex:1; background:var(--text-muted); font-size:11px; padding:6px; border:none; border-radius:4px; cursor:pointer; color:white;">➕ Add Macro</button>
                <button type="button" onclick="addFolderFromTree()" style="flex:1; background:var(--text-muted); font-size:11px; padding:6px; border:none; border-radius:4px; cursor:pointer; color:white;">➕ Add Folder</button>
              </div>
            </div>
            
            <!-- Lado Direito: Editor do Passo Focado -->
            <div id="tree_node_editor_panel" style="flex:1.4; min-width:260px; background:#ffffff; border:1px solid var(--border-color); border-radius:8px; padding:12px;">
              <!-- Carregado Dinamicamente via JS -->
            </div>
          </div>
        </div>

        <!-- MODO 2: EDITOR DE CÓDIGO BRUTO (RAW) -->
        <div id="raw_editor_container" style="display:none; margin-bottom:15px;">
          <p>Edit, paste or backup your raw JSON configuration code directly below.</p>
          <textarea id="rawJsonTextarea" style="height:380px; font-family:monospace; font-size:13px; line-height:1.4; padding:12px;"></textarea>
        </div>

        <input type="submit" value="Save Settings and Reboot Device" style="width:100%; background:var(--primary); font-weight:bold; border:none; border-radius:6px; cursor:pointer; padding:12px;">
      </form>
    </div>

  </div>

  <script src="/script.js"></script>
</body>
</html>
)rawhtml";

#endif
