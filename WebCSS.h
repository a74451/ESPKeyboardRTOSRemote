#ifndef WEBCSS_H
#define WEBCSS_H

#include <pgmspace.h>

const char STYLE_CSS[] PROGMEM = R"rawcss(
:root {
  --primary: #2563eb;
  --primary-hover: #1d4ed8;
  --bg-main: #f8fafc;
  --bg-card: #ffffff;
  --text-dark: #0f172a;
  --text-muted: #64748b;
  --border-color: #cbd5e1;
}
body {
  font-family: system-ui, -apple-system, sans-serif;
  background: var(--bg-main);
  padding: 20px;
  color: var(--text-dark);
  margin: 0;
}
.container {
  max-width: 680px;
  margin: 0 auto;
  background: var(--bg-card);
  padding: 24px;
  border-radius: 12px;
  box-shadow: 0 4px 12px rgba(0,0,0,0.05);
  border: 1px solid #e2e8f0;
}
h2 {
  color: var(--primary);
  margin-top: 0;
  font-size: 22px;
  font-weight: 700;
  display: flex;
  align-items: center;
  gap: 8px;
}
h3 {
  font-size: 16px;
  margin-top: 0;
  color: var(--text-dark);
}
p {
  font-size: 13px;
  color: var(--text-muted);
  line-height: 1.5;
  margin-top: 0;
}
textarea, input[type='text'], input[type='number'], select {
  width: 100%;
  padding: 8px 12px;
  font-size: 14px;
  border: 1px solid var(--border-color);
  border-radius: 6px;
  box-sizing: border-box;
  background: #fff;
  color: var(--text-dark);
  transition: border-color 0.15s;
}
textarea:focus, input[type='text']:focus, input[type='number']:focus, select:focus {
  outline: none;
  border-color: var(--primary);
}
input[type='submit'], button {
  padding: 10px 18px;
  background: var(--primary);
  color: #fff;
  border: none;
  border-radius: 6px;
  cursor: pointer;
  font-size: 14px;
  font-weight: 500;
  transition: background 0.15s;
}
input[type='submit']:hover, button:hover {
  background: var(--primary-hover);
}
.tab {
  display: none;
} 
.tab-active {
  display: block;
}
.tab-buttons {
  margin-bottom: 20px;
  display: flex;
  gap: 6px;
  overflow-x: auto;
  border-bottom: 1px solid #e2e8f0;
  padding-bottom: 8px;
}
.tab-btn {
  flex: 1;
  padding: 8px 12px;
  background: transparent;
  color: var(--text-muted);
  border: none;
  cursor: pointer;
  border-radius: 6px;
  white-space: nowrap;
  font-weight: 500;
}
.tab-btn.active {
  background: #eff6ff;
  color: var(--primary);
  font-weight: 600;
}
.btn-shortcut {
  width: 100%;
  text-align: left;
  background: #f1f5f9;
  color: var(--text-dark);
  border: 1px solid #e2e8f0;
  padding: 12px 16px;
  margin-bottom: 8px;
  border-radius: 6px;
  font-size: 14px;
  font-weight: 600;
  cursor: pointer;
  transition: 0.15s;
  display: flex;
  align-items: center;
  gap: 8px;
}
.btn-shortcut:hover {
  background: #e2e8f0;
}
.btn-shortcut:active {
  background: #cbd5e1;
}
summary:hover {
  background: #f8fafc;
}
.step-row {
  display: flex;
  gap: 8px;
  margin-bottom: 8px;
  align-items: center;
  background: #fff;
  padding: 8px;
  border: 1px solid #e2e8f0;
  border-radius: 6px;
  transition: border 0.1s;
}
.mode-selector {
  display: flex;
  background: #e2e8f0;
  border-radius: 6px;
  padding: 3px;
}
.mode-btn {
  flex: 1;
  background: transparent;
  color: #475569;
  border: none;
  padding: 6px 12px;
  font-size: 12px;
  font-weight: bold;
  border-radius: 4px;
  cursor: pointer;
  transition: 0.15s;
}
.mode-btn.active {
  background: #fff;
  color: #0f172a;
  box-shadow: 0 1px 2px rgba(0,0,0,0.05);
}
.tree-folder-row {
  padding: 6px;
  border-radius: 6px;
  transition: 0.15s;
  background: #fff;
  border: 1px solid transparent;
}
.tree-item {
  padding: 6px;
  border-radius: 6px;
  transition: 0.15s;
  background: #fff;
  border: 1px solid transparent;
  user-select: none;
}
.tree-item:active, .tree-folder-row:active {
  opacity: 0.5;
}
.dropzone-root {
  border: 1.5px dashed var(--border-color);
  background: #f8fafc;
  padding: 12px;
  border-radius: 6px;
  text-align: center;
  cursor: pointer;
  margin-bottom: 15px;
  font-size: 12px;
  font-weight: bold;
  color: var(--text-muted);
  transition: 0.2s;
}
.dropzone-root:hover {
  background: #f1f5f9;
  color: var(--text-dark);
  border-color: var(--text-muted);
}
)rawcss";

#endif