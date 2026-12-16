#ifndef WEBJS_H
#define WEBJS_H

#include <pgmspace.h>

const char SCRIPT_JS[] PROGMEM = R"rawjs(
function openTab(tabName, btn) {
  let tabs = document.getElementsByClassName('tab');
  for(let i=0; i<tabs.length; i++) tabs[i].className = 'tab';
  document.getElementById(tabName).className = 'tab tab-active';
  let btns = document.getElementsByClassName('tab-btn');
  for(let i=0; i<btns.length; i++) btns[i].className = 'tab-btn';
  btn.className = 'tab-btn active';
}

let lastLength = 0;
// As teclas vao uma de cada vez, na ordem: a proxima requisicao so sai quando a anterior
// termina (requisicoes em paralelo podiam chegar fora de ordem e trocar letras).
let typingChain = Promise.resolve();
function sendTyping(url) {
  typingChain = typingChain.then(() => fetch(url)).catch(() => {});
}

function sendChar(input) {
  let text = input.value;
  if (text.length > lastLength) {
    let newChar = text.substring(lastLength);
    sendTyping('/type?c=' + encodeURIComponent(newChar));
  } else if (text.length < lastLength) {
    sendTyping('/type?c=BACKSPACE&n=' + (lastLength - text.length));
  }
  lastLength = text.length;
}

function sendEnter() {
  sendTyping('/type?c=ENTER');
  const input = document.getElementById("realtime_input");
  input.value = "";
  lastLength = 0;
  input.focus(); 
}

function sendBlock() {
  let text = document.getElementById('block_textarea').value;
  fetch('/type', {
    method: 'POST',
    headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
    body: 'block=' + encodeURIComponent(text)
  }).then(() => document.getElementById('block_textarea').value = '');
}

function triggerShortcut(id) {
  fetch('/execute?id=' + id);
}

// --- CONSTRUTOR DE ÁRVORE RECURSIVA ---
let shortcutsTree = [];
let selectedTreePathStr = null; 
let currentMode = 'tree'; 
let shortcutGlobalIndex = 0;

function parsePayloadToSteps(content) {
  if (typeof content === 'string') {
    if (content.startsWith('H:M:')) {
      return [{ type: 'mouse', val: content }];
    }
    if (content.includes('+') || content.startsWith('KEY_') || content.startsWith('HOLD:') || content.startsWith('RELEASE:') || content.startsWith('ALT:')) {
      return [{ type: 'key', val: content }];
    }
    return [{ type: 'text', val: content }];
  } 
  else if (Array.isArray(content)) {
    return content.map(el => {
      if (typeof el === 'string') {
        if (el.startsWith('H:M:')) {
          return { type: 'mouse', val: el };
        }
        if (el.includes('+') || el.startsWith('KEY_') || el.startsWith('HOLD:') || el.startsWith('RELEASE:') || el.startsWith('ALT:')) {
          return { type: 'key', val: el };
        }
        return { type: 'text', val: el };
      } 
      else if (typeof el === 'object' && el !== null) {
        if ('delay' in el) {
          return { type: 'delay', val: el.delay };
        }
        if ('delay_random' in el) {
          return { type: 'delay_random', val: el.delay_random };
        }
        if ('loop' in el) {
          return { type: 'loop', val: el.loop };
        }
        if ('typing_delay' in el) {
          return { type: 'typing_delay', val: el.typing_delay };
        }
      }
      return { type: 'text', val: '' };
    });
  }
  return [{ type: 'text', val: '' }];
}

function jsonToTree(obj) {
  let list = [];
  for (let key in obj) {
    if (typeof obj[key] === 'object' && obj[key] !== null && !Array.isArray(obj[key])) {
      list.push({
        type: 'folder',
        name: key,
        children: jsonToTree(obj[key])
      });
    } else {
      list.push({
        type: 'item',
        name: key,
        steps: parsePayloadToSteps(obj[key])
      });
    }
  }
  return list;
}

function treeToJson(treeList) {
  let obj = {};
  for (let node of treeList) {
    if (node.type === 'folder') {
      obj[node.name] = treeToJson(node.children);
    } else {
      let steps = node.steps || [];
      if (steps.length === 1 && (steps[0].type === 'text' || steps[0].type === 'key' || steps[0].type === 'mouse')) {
        obj[node.name] = steps[0].val;
      } else if (steps.length > 0) {
        obj[node.name] = steps.map(s => {
          if (s.type === 'delay') {
            return { delay: parseInt(s.val) || 100 };
          } 
          else if (s.type === 'delay_random') {
            let range = Array.isArray(s.val) ? s.val : [1000, 2000];
            return { delay_random: [parseInt(range[0]) || 100, parseInt(range[1]) || 500] };
          }
          else if (s.type === 'loop') {
            let cleanVal = s.val.toString().trim();
            let num = parseInt(cleanVal);
            return { loop: isNaN(num) ? cleanVal : num };
          }
          else if (s.type === 'typing_delay') {
            return { typing_delay: parseInt(s.val) || 5 };
          }
          return s.val;
        });
      } else {
        obj[node.name] = "";
      }
    }
  }
  return obj;
}

function buildShortcutsHTML_JS(obj) {
  let html = "";
  for (let key in obj) {
    if (typeof obj[key] === 'object' && obj[key] !== null && !Array.isArray(obj[key])) {
      shortcutGlobalIndex++; 
      html += `<details style="margin-bottom: 8px; border: 1px solid #e2e8f0; border-radius: 8px; background: #fff; overflow:hidden;">`;
      html += `<summary style="font-weight: 600; cursor: pointer; padding: 12px; color: var(--primary); outline: none; user-select: none; font-size:14px; background: #f8fafc;">📁 ${key}</summary>`;
      html += `<div style="padding: 12px; background: #ffffff; border-top: 1px solid #e2e8f0; display:flex; flex-direction:column; gap:4px;">`;
      html += buildShortcutsHTML_JS(obj[key]);
      html += `</div>`;
      html += `</details>`;
    } else {
      html += `<button class='btn-shortcut' onclick='triggerShortcut(${shortcutGlobalIndex})'>⚡ ${key}</button>`;
      shortcutGlobalIndex++; 
    }
  }
  return html;
}

function packVisualData() {
  const parsedObj = treeToJson(shortcutsTree);
  const jsonStr = JSON.stringify(parsedObj, null, 2);
  
  document.getElementById('jsonData').value = jsonStr;
  const rawTextarea = document.getElementById('rawJsonTextarea');
  if (rawTextarea) {
    rawTextarea.value = jsonStr;
  }
}

function getNodeByPathStr(pathStr) {
  if (!pathStr) return null;
  const path = pathStr.split(',').map(Number);
  let current = shortcutsTree;
  for (let i = 0; i < path.length - 1; i++) {
    current = current[path[i]].children;
  }
  return current[path[path.length - 1]];
}

function packTreeEditorSelection() {
  if (!selectedTreePathStr) return;
  const item = getNodeByPathStr(selectedTreePathStr);
  if (!item) return;
  
  const nameInput = document.getElementById('tree_node_name');
  if (nameInput) item.name = nameInput.value.trim();
  
  if (item.type !== 'folder' && item.steps) {
    item.steps.forEach((step, stepIndex) => {
      const selectType = document.getElementById('tree_step_type_' + stepIndex);
      if (!selectType) return;
      const currentType = selectType.value;
      step.type = currentType;

      if (currentType === 'text' || currentType === 'key') {
        const input = document.getElementById('tree_step_val_' + stepIndex);
        if (input) step.val = input.value;
      } 
      else if (currentType === 'delay') {
        const input = document.getElementById('tree_step_val_' + stepIndex);
        if (input) step.val = parseInt(input.value) || 0;
      } 
      else if (currentType === 'typing_delay') {
        const input = document.getElementById('tree_step_val_' + stepIndex);
        if (input) step.val = parseInt(input.value) || 5;
      }
      else if (currentType === 'delay_random') {
        const minInput = document.getElementById('tree_step_random_min_' + stepIndex);
        const maxInput = document.getElementById('tree_step_random_max_' + stepIndex);
        if (minInput && maxInput) {
          step.val = [parseInt(minInput.value) || 100, parseInt(maxInput.value) || 500];
        } else {
          step.val = [100, 500];
        }
      }
      else if (currentType === 'loop') {
        const loopType = document.getElementById('tree_step_loop_type_' + stepIndex);
        if (loopType) {
          if (loopType.value === 'infinite') {
            step.val = 'infinite';
          } else {
            const valInput = document.getElementById('tree_step_loop_val_' + stepIndex);
            step.val = valInput ? (parseInt(valInput.value) || 1) : 1;
          }
        }
      } 
      else if (currentType === 'mouse') {
        const xVal = document.getElementById('tree_step_mouse_x_' + stepIndex)?.value || '0';
        const yVal = document.getElementById('tree_step_mouse_y_' + stepIndex)?.value || '0';
        step.val = `H:M:${xVal},${yVal}`;
      }
    });
  }
}

function setEditorMode(mode) {
  if (mode === currentMode) return;

  if (currentMode === 'tree') {
    packTreeEditorSelection();
    packVisualData();
  }

  if (currentMode === 'raw') {
    try {
      const rawText = document.getElementById('rawJsonTextarea').value.trim();
      const parsed = JSON.parse(rawText || '{}');
      
      document.getElementById('jsonData').value = rawText;
      shortcutsTree = jsonToTree(parsed);
    } catch(e) {
      alert('Cannot switch mode! Syntax error in your JSON:\n' + e.message);
      return;
    }
  }

  currentMode = mode;
  
  document.querySelectorAll('.mode-btn').forEach(btn => btn.classList.remove('active'));
  document.getElementById('mode_btn_' + mode).classList.add('active');

  if (mode === 'tree') {
    selectedTreePathStr = null;
    renderTreeExplorer();
    renderTreeEditorPanel();
    document.getElementById('tree_explorer_container').style.display = 'block';
    document.getElementById('raw_editor_container').style.display = 'none';
  } else if (mode === 'raw') {
    packVisualData(); 
    document.getElementById('tree_explorer_container').style.display = 'none';
    document.getElementById('raw_editor_container').style.display = 'block';
  }
}

function generateTreeHtml(treeList, parentPath = []) {
  let html = '';
  treeList.forEach((node, index) => {
    const currentPath = [...parentPath, index];
    const currentPathStr = currentPath.join(',');
    const isSelected = (currentPathStr === selectedTreePathStr);
    
    const activeStyle = isSelected 
      ? 'background:#eff6ff; color:var(--primary); font-weight:bold; border: 1px solid #bfdbfe;' 
      : 'color: var(--text-dark); border: 1px solid transparent;';
      
    if (node.type === 'folder') {
      html += `
        <div style="margin-left:12px; margin-bottom:6px; border-left: 1px dashed var(--border-color); padding-left:10px;">
          <div class="tree-folder-row" 
                draggable="true" 
                ondragstart="dragStart(event, '${currentPathStr}')"
                ondragover="dragOver(event)"
                ondragleave="dragLeave(event)"
                ondrop="drop(event, '${currentPathStr}')"
                onclick="selectTreeItem('${currentPathStr}', event)"
                style="display:flex; align-items:center; gap:6px; cursor:pointer; padding:4px 6px; border-radius:6px; ${activeStyle}">
            <span onclick="toggleFolderIcon(this, event)" style="font-weight:bold; color:var(--primary); font-size:14px; user-select:none;">📂</span>
            <span style="font-weight:bold; font-size:13px;">${node.name || 'Unnamed Folder'}</span>
          </div>
          <div class="folder-content" style="display:block; margin-top:4px;">
            ${generateTreeHtml(node.children, currentPath)}
            ${node.children.length === 0 ? `
              <div class="dropzone-empty"
                    ondragover="allowDrop(event)"
                    ondragenter="dragEnter(event)"
                    ondragleave="dragLeave(event)"
                    ondrop="dropOnEmptyFolder(event, '${currentPathStr}')"
                    style="margin-left:22px; margin-top:4px; padding:6px; font-size:11px; color:var(--text-muted); border:1px dashed var(--border-color); border-radius:4px; text-align:center;">
                Empty folder - Drop inside
              </div>
            ` : ''}
          </div>
        </div>`;
    } else {
      html += `
        <div style="margin-left:24px; padding:2px 0; font-size:13px;">
          <div class="tree-item" 
                draggable="true" 
                ondragstart="dragStart(event, '${currentPathStr}')" 
                ondragover="dragOver(event)"
                ondragleave="dragLeave(event)"
                ondrop="drop(event, '${currentPathStr}')"
                onclick="selectTreeItem('${currentPathStr}', event)" 
                style="cursor:pointer; display:inline-flex; align-items:center; gap:4px; padding:4px 6px; border-radius:6px; width:calc(100% - 12px); ${activeStyle}">
            <span>⚡</span> <span style="font-size:13px;">${node.name || 'Unnamed'}</span>
          </div>
        </div>`;
    }
  });
  return html;
}

function toggleFolderIcon(element, event) {
  if (event) event.stopPropagation();
  const folderRow = element.parentElement;
  const content = folderRow.nextElementSibling;
  if (content.style.display === 'none') {
    content.style.display = 'block';
    element.innerHTML = '📂';
  } else {
    content.style.display = 'none';
    element.innerHTML = '📁';
  }
}

function renderTreeExplorer() {
  const container = document.getElementById('tree_directory_container');
  container.innerHTML = generateTreeHtml(shortcutsTree);
}

function selectTreeItem(pathStr, event) {
  if (event) event.stopPropagation();
  packTreeEditorSelection();
  selectedTreePathStr = pathStr;
  renderTreeExplorer();
  renderTreeEditorPanel();
}

function toggleLoopTypeDisplay(stepIndex, selectValue) {
  const numInput = document.getElementById('tree_step_loop_val_' + stepIndex);
  if (numInput) {
    numInput.style.display = (selectValue === 'infinite') ? 'none' : 'inline-block';
  }
}

function renderTreeEditorPanel() {
  const panel = document.getElementById('tree_node_editor_panel');
  if (!selectedTreePathStr) {
    panel.innerHTML = '<p style="color:var(--text-muted); font-size:13px; text-align:center; margin-top:40px;">Select an item from the Directory Tree on the left or drag elements to reorder them.</p>';
    return;
  }

  const item = getNodeByPathStr(selectedTreePathStr);
  if (!item) {
    selectedTreePathStr = null;
    panel.innerHTML = '';
    return;
  }

  let stepsHtml = '';
  const isFolder = item.type === 'folder';
  
  if (isFolder) {
    stepsHtml = `<p style="color:var(--text-muted); font-size:12px;">This is a folder. Drag items inside it to group them, or drag the folder itself to adjust its position.</p>`;
  } else {
    const steps = item.steps || [];
    steps.forEach((step, stepIndex) => {
      let inputFieldHtml = '';
      
      if (step.type === 'text') {
        inputFieldHtml = `<input type="text" id="tree_step_val_${stepIndex}" value="${step.val.toString().replace(/"/g, '&quot;')}" placeholder="Text content to type" style="flex:1; padding:4px 8px; font-size:12px;" required>`;
      } 
      else if (step.type === 'key') {
        inputFieldHtml = `<input type="text" id="tree_step_val_${stepIndex}" value="${step.val.toString().replace(/"/g, '&quot;')}" list="keys_list" placeholder="Key combo (e.g., ALT:64, HOLD:KEY_W, KEY_LEFT_CTRL+c)" style="flex:1; padding:4px 8px; font-size:12px;" required>`;
      } 
      else if (step.type === 'delay') {
        inputFieldHtml = `
          <div style="display:flex; align-items:center; gap:4px; flex:1;">
            <input type="number" id="tree_step_val_${stepIndex}" value="${parseInt(step.val) || 100}" min="1" placeholder="ms" style="width:100px; padding:4px 8px; font-size:12px;" required>
            <span style="font-size:11px; color:var(--text-muted)">ms</span>
          </div>`;
      } 
      else if (step.type === 'typing_delay') {
        inputFieldHtml = `
          <div style="display:flex; align-items:center; gap:4px; flex:1;">
            <input type="number" id="tree_step_val_${stepIndex}" value="${parseInt(step.val) || 5}" min="1" max="5000" placeholder="ms" style="width:100px; padding:4px 8px; font-size:12px;" required>
            <span style="font-size:11px; color:var(--text-muted)">ms (typing speed)</span>
          </div>`;
      } 
      else if (step.type === 'delay_random') {
        let minVal = 500, maxVal = 1500;
        if (Array.isArray(step.val) && step.val.length === 2) {
          minVal = step.val[0];
          maxVal = step.val[1];
        }
        inputFieldHtml = `
          <div style="display:flex; align-items:center; gap:4px; flex:1;">
            <span style="font-size:11px; color:var(--text-muted)">Min:</span>
            <input type="number" id="tree_step_random_min_${stepIndex}" value="${minVal}" min="1" placeholder="ms" style="width:65px; padding:4px; font-size:11px;" required>
            <span style="font-size:11px; color:var(--text-muted)">Max:</span>
            <input type="number" id="tree_step_random_max_${stepIndex}" value="${maxVal}" min="1" placeholder="ms" style="width:65px; padding:4px; font-size:11px;" required>
            <span style="font-size:11px; color:var(--text-muted)">ms</span>
          </div>`;
      }
      else if (step.type === 'loop') {
        const isInfinite = step.val === 'infinite' || step.val === 'Infinite';
        const loopVal = isInfinite ? 5 : (parseInt(step.val) || 1);
        inputFieldHtml = `
          <div style="display:flex; align-items:center; gap:6px; flex:1;">
            <select id="tree_step_loop_type_${stepIndex}" onchange="toggleLoopTypeDisplay(${stepIndex}, this.value)" style="width:100px; padding:4px; font-size:12px;">
              <option value="infinite" ${isInfinite ? 'selected' : ''}>Infinite</option>
              <option value="count" ${!isInfinite ? 'selected' : ''}>Count</option>
            </select>
            <input type="number" id="tree_step_loop_val_${stepIndex}" value="${loopVal}" min="1" placeholder="Times" style="width:80px; padding:4px 8px; font-size:12px; display:${isInfinite ? 'none' : 'inline-block'};" required>
          </div>`;
      } 
      else if (step.type === 'mouse') {
        let mouseX = 0;
        let mouseY = 0;
        if (step.val && step.val.startsWith('H:M:')) {
          const coords = step.val.replace('H:M:', '').split(',');
          mouseX = parseInt(coords[0]) || 0;
          mouseY = parseInt(coords[1]) || 0;
        }
        inputFieldHtml = `
          <div style="display:flex; align-items:center; gap:6px; flex:1;">
            <span style="font-size:11px; color:var(--text-muted);">X:</span>
            <input type="number" id="tree_step_mouse_x_${stepIndex}" value="${mouseX}" placeholder="Horizontal px" style="width:80px; padding:4px; font-size:12px;" required>
            <span style="font-size:11px; color:var(--text-muted);">Y:</span>
            <input type="number" id="tree_step_mouse_y_${stepIndex}" value="${mouseY}" placeholder="Vertical px" style="width:80px; padding:4px; font-size:12px;" required>
          </div>`;
      }

      stepsHtml += `
        <div class="step-row" 
              draggable="true"
              ondragstart="dragStepStart(event, ${stepIndex})"
              ondragover="dragStepOver(event)"
              ondragleave="dragStepLeave(event)"
              ondrop="dropStep(event, ${stepIndex})">
          <span style="color:var(--text-muted); font-weight:bold; padding-right:4px; cursor:grab; user-select:none;">☰</span>
          <select id="tree_step_type_${stepIndex}" onchange="updateTreeStepType(${stepIndex}, this.value)" style="width:85px; padding:4px; font-size:11px; background:#f8fafc;">
            <option value="text" ${step.type === 'text' ? 'selected' : ''}>Text</option>
            <option value="key" ${step.type === 'key' ? 'selected' : ''}>Key/ALT/Hold</option>
            <option value="mouse" ${step.type === 'mouse' ? 'selected' : ''}>Mouse</option>
            <option value="delay" ${step.type === 'delay' ? 'selected' : ''}>Delay</option>
            <option value="typing_delay" ${step.type === 'typing_delay' ? 'selected' : ''}>Type Speed</option>
            <option value="delay_random" ${step.type === 'delay_random' ? 'selected' : ''}>Rand Delay</option>
            <option value="loop" ${step.type === 'loop' ? 'selected' : ''}>Loop</option>
          </select>
          <div style="flex:1; display:flex;">
            ${inputFieldHtml}
          </div>
          <button type="button" onclick="deleteTreeStep(${stepIndex})" style="background:#ef4444; padding:4px 8px; font-size:11px; border:none; border-radius:4px; color:white; cursor:pointer;">X</button>
        </div>
      `;
    });
  }

  panel.innerHTML = `
    <div style="margin-bottom:14px;">
      <label style="font-size:11px; font-weight:bold; color:var(--text-muted); text-transform: uppercase;">${isFolder ? 'Folder' : 'Shortcut'} Name</label>
      <input type="text" id="tree_node_name" value="${item.name.replace(/"/g, '&quot;')}" style="margin-top:4px; padding:8px; font-size:13px;" required>
    </div>
    ${!isFolder ? `
    <div style="margin-bottom:14px;">
      <label style="font-size:11px; font-weight:bold; color:var(--text-muted); text-transform: uppercase;">Execution Steps (Drag ☰ to reorder)</label>
      <div style="margin-top:6px; max-height:240px; overflow-y:auto; border:1px solid #e2e8f0; border-radius:6px; padding:6px; background:#f8fafc;">${stepsHtml}</div>
      <button type="button" onclick="addTreeStep()" style="background:var(--text-muted); padding:6px 12px; font-size:11px; border-radius:4px; margin-top:6px; cursor:pointer; color:white; border:none;">➕ Add Step</button>
    </div>
    ` : stepsHtml}
    <div style="display:flex; justify-content:space-between; margin-top:15px; border-top:1px solid #e2e8f0; padding-top:12px;">
      <button type="button" onclick="deleteShortcutFromTree()" style="background:#dc3545; padding:6px 12px; font-size:11px; border:none; border-radius:4px; cursor:pointer; color:white;">Delete ${isFolder ? 'Folder' : 'Macro'}</button>
    </div>
  `;
}

function updateTreeStepType(stepIndex, type) {
  const item = getNodeByPathStr(selectedTreePathStr);
  item.steps[stepIndex].type = type;
  if (type === 'mouse') {
    item.steps[stepIndex].val = 'H:M:0,0';
  } else if (type === 'loop') {
    item.steps[stepIndex].val = 'infinite';
  } else if (type === 'delay') {
    item.steps[stepIndex].val = 100;
  } else if (type === 'typing_delay') {
    item.steps[stepIndex].val = 5;
  } else if (type === 'delay_random') {
    item.steps[stepIndex].val = [500, 1500];
  } else {
    item.steps[stepIndex].val = '';
  }
  renderTreeEditorPanel();
}

function addTreeStep() {
  packTreeEditorSelection();
  const item = getNodeByPathStr(selectedTreePathStr);
  item.steps.push({ type: 'text', val: '' });
  renderTreeEditorPanel();
}

function deleteTreeStep(stepIndex) {
  packTreeEditorSelection();
  const item = getNodeByPathStr(selectedTreePathStr);
  item.steps.splice(stepIndex, 1);
  renderTreeEditorPanel();
}

function addShortcutFromTree() {
  packTreeEditorSelection();
  shortcutsTree.push({ type: 'item', name: 'New Macro', steps: [{ type: 'text', val: '' }] });
  selectedTreePathStr = String(shortcutsTree.length - 1);
  renderTreeExplorer();
  renderTreeEditorPanel();
}

function addFolderFromTree() {
  packTreeEditorSelection();
  shortcutsTree.push({ type: 'folder', name: 'New Folder', children: [] });
  selectedTreePathStr = String(shortcutsTree.length - 1);
  renderTreeExplorer();
  renderTreeEditorPanel();
}

function deleteShortcutFromTree() {
  if (!selectedTreePathStr) return;
  const path = selectedTreePathStr.split(',').map(Number);
  removeNodeAtPath(shortcutsTree, path);
  selectedTreePathStr = null;
  renderTreeExplorer();
  renderTreeEditorPanel();
}

// --- DRAG AND DROP (TREE) ---
function dragStart(event, pathStr) {
  event.dataTransfer.setData("text/plain", pathStr);
  event.stopPropagation();
}

function allowDrop(event) {
  event.preventDefault(); 
}

function dragEnter(event) {
  if (event.target.classList.contains('dropzone-root') || event.target.classList.contains('dropzone-empty')) {
    event.target.style.background = "#eff6ff"; 
    event.target.style.borderColor = "var(--primary)";
  }
}

function dragLeave(event) {
  if (event.target.classList.contains('dropzone-root') || event.target.classList.contains('dropzone-empty')) {
    event.target.style.background = ""; 
    event.target.style.borderColor = "";
  }
}

function dragOver(event) {
  event.preventDefault();
  event.stopPropagation();
  const rect = event.currentTarget.getBoundingClientRect();
  const relativeY = event.clientY - rect.top;
  if (relativeY < rect.height / 2) {
    event.currentTarget.style.borderTop = "2px solid var(--primary)";
    event.currentTarget.style.borderBottom = "1px solid transparent";
  } else {
    event.currentTarget.style.borderTop = "1px solid transparent";
    event.currentTarget.style.borderBottom = "2px solid var(--primary)";
  }
}

function drop(event, targetPathStr) {
  event.preventDefault();
  event.stopPropagation();
  
  const targetEl = event.currentTarget;
  targetEl.style.borderTop = "1px solid transparent";
  targetEl.style.borderBottom = "1px solid transparent";
  
  const srcPathStr = event.dataTransfer.getData("text/plain");
  if (!srcPathStr || srcPathStr === targetPathStr || srcPathStr.startsWith("step:")) return;
  
  if (targetPathStr.startsWith(srcPathStr + ',')) {
    alert("Cannot drag parent element inside its own child.");
    return;
  }
  
  const srcPath = srcPathStr.split(',').map(Number);
  const targetPath = targetPathStr.split(',').map(Number);
  
  const rect = targetEl.getBoundingClientRect();
  const relativeY = event.clientY - rect.top;
  const insertBefore = (relativeY < rect.height / 2);
  
  moveTreeNode(srcPath, targetPath, insertBefore);
  
  selectedTreePathStr = null; 
  renderTreeExplorer();
  renderTreeEditorPanel();
}

function dropOnEmptyFolder(event, folderPathStr) {
  event.preventDefault();
  event.stopPropagation();
  event.currentTarget.style.background = "";
  event.currentTarget.style.borderColor = "";
  
  const srcPathStr = event.dataTransfer.getData("text/plain");
  if (!srcPathStr || srcPathStr.startsWith("step:")) return;
  if (folderPathStr.startsWith(srcPathStr + ',')) return;

  const srcPath = srcPathStr.split(',').map(Number);
  const folderPath = folderPathStr.split(',').map(Number);
  
  const nodeToMove = removeNodeAtPath(shortcutsTree, srcPath);
  
  let current = shortcutsTree;
  for (let idx of folderPath) {
    current = current[idx].children;
  }
  current.push(nodeToMove);
  
  selectedTreePathStr = null;
  renderTreeExplorer();
  renderTreeEditorPanel();
}

function dropOnRoot(event) {
  event.preventDefault();
  event.stopPropagation();
  event.currentTarget.style.background = "";
  event.currentTarget.style.borderColor = "";
  
  const srcPathStr = event.dataTransfer.getData("text/plain");
  if (!srcPathStr || srcPathStr.startsWith("step:")) return;
  
  const srcPath = srcPathStr.split(',').map(Number);
  const nodeToMove = removeNodeAtPath(shortcutsTree, srcPath);
  
  shortcutsTree.push(nodeToMove);
  selectedTreePathStr = null;
  renderTreeExplorer();
  renderTreeEditorPanel();
}

function removeNodeAtPath(tree, path) {
  let currentList = tree;
  for (let i = 0; i < path.length - 1; i++) {
    currentList = currentList[path[i]].children;
  }
  const indexToRemove = path[path.length - 1];
  const [removedNode] = currentList.splice(indexToRemove, 1);
  return removedNode;
}

function insertNodeAtPath(tree, path, node, insertBefore) {
  let currentList = tree;
  for (let i = 0; i < path.length - 1; i++) {
    currentList = currentList[path[i]].children;
  }
  let targetIndex = path[path.length - 1];
  if (!insertBefore) {
    targetIndex += 1;
  }
  currentList.splice(targetIndex, 0, node);
}

function moveTreeNode(srcPath, targetPath, insertBefore) {
  let currentList = shortcutsTree;
  for (let i = 0; i < srcPath.length - 1; i++) {
    currentList = currentList[srcPath[i]].children;
  }
  const nodeToMove = currentList[srcPath[srcPath.length - 1]];
  
  removeNodeAtPath(shortcutsTree, srcPath);
  
  let pathsShareParent = true;
  if (srcPath.length === targetPath.length) {
    for (let i = 0; i < srcPath.length - 1; i++) {
      if (srcPath[i] !== targetPath[i]) {
        pathsShareParent = false;
        break;
      }
    }
  } else {
    pathsShareParent = false;
  }
  
  let adjustedTargetPath = [...targetPath];
  if (pathsShareParent) {
    const srcIdx = srcPath[srcPath.length - 1];
    const targetIdx = targetPath[targetPath.length - 1];
    if (srcIdx < targetIdx) {
      adjustedTargetPath[adjustedTargetPath.length - 1]--;
    }
  }
  
  insertNodeAtPath(shortcutsTree, adjustedTargetPath, nodeToMove, insertBefore);
}

// --- DRAG AND DROP (STEPS) ---
function dragStepStart(event, index) {
  event.dataTransfer.setData("text/plain", "step:" + index);
  event.stopPropagation();
}

// --- NOVO: SALVAMENTO EM TEMPO REAL COM DEBOUNCE DE 400MS ---
let saveTimeout = null;
function queueLiveSave() {
  clearTimeout(saveTimeout);
  saveTimeout = setTimeout(() => {
    const delayVal = document.getElementById('web_typing_delay').value;
    const rotVal = document.getElementById('web_rotation').value;
    fetch(`/set-sys?delay=${delayVal}&rotation=${rotVal}`)
      .then(r => console.log('System settings auto-saved.'));
  }, 400); 
}

function dragStepOver(event) {
  event.preventDefault();
  event.stopPropagation();
  const rect = event.currentTarget.getBoundingClientRect();
  const relativeY = event.clientY - rect.top;
  if (relativeY < rect.height / 2) {
    event.currentTarget.style.borderTop = "2px solid var(--primary)";
    event.currentTarget.style.borderBottom = "1px solid #e2e8f0";
  } else {
    event.currentTarget.style.borderTop = "1px solid #e2e8f0";
    event.currentTarget.style.borderBottom = "2px solid var(--primary)";
  }
}

function dragStepLeave(event) {
  event.currentTarget.style.borderTop = "1px solid #e2e8f0";
  event.currentTarget.style.borderBottom = "1px solid #e2e8f0";
}

function dropStep(event, targetIndex) {
  event.preventDefault();
  event.stopPropagation();
  
  const targetEl = event.currentTarget;
  targetEl.style.borderTop = "1px solid #e2e8f0";
  targetEl.style.borderBottom = "1px solid #e2e8f0";
  
  const data = event.dataTransfer.getData("text/plain");
  if (!data || !data.startsWith("step:")) return;
  
  const srcIndex = parseInt(data.split(":")[1]);
  if (srcIndex === targetIndex) return;

  const rect = targetEl.getBoundingClientRect();
  const relativeY = event.clientY - rect.top;
  const insertBefore = (relativeY < rect.height / 2);

  packTreeEditorSelection();

  const item = getNodeByPathStr(selectedTreePathStr);
  if (!item || !item.steps) return;

  const [movedStep] = item.steps.splice(srcIndex, 1);
  
  let adjustedTargetIndex = targetIndex;
  if (srcIndex < targetIndex) {
    adjustedTargetIndex--;
  }
  if (!insertBefore) {
    adjustedTargetIndex++;
  }

  item.steps.splice(adjustedTargetIndex, 0, movedStep);
  renderTreeEditorPanel();
}

function packAndSubmit() {
  if (currentMode === 'raw') {
    try {
      const rawVal = document.getElementById('rawJsonTextarea').value;
      JSON.parse(rawVal);
      document.getElementById('jsonData').value = rawVal;
      return true;
    } catch(e) {
      alert('Syntax error! Cannot save invalid JSON:\n' + e.message);
      return false;
    }
  }

  if (currentMode === 'tree') {
    packTreeEditorSelection();
  }
  
  packVisualData();
  return true;
}

function loadDefaultMockupConfig() {
  const defaultMockup = {
    "Lock Screen": "KEY_LEFT_GUI+l",
    "Diagnostics": {
      "Flush DNS": "ipconfig /flushdns\n",
      "Ping Google": "ping 8.8.8.8\n"
    },
    "Sysadmin Options": {
      "List Active Users": "query session\n"
    }
  };
  initializeUI(defaultMockup);
}

function initializeUI(parsedJson) {
  const formattedJsonText = JSON.stringify(parsedJson, null, 2);
  
  document.getElementById('jsonData').value = formattedJsonText;
  document.getElementById('rawJsonTextarea').value = formattedJsonText;
  
  shortcutsTree = jsonToTree(parsedJson);
  
  shortcutGlobalIndex = 0;
  const containerShortcuts = document.getElementById('shortcuts_container');
  if (containerShortcuts) {
    containerShortcuts.innerHTML = buildShortcutsHTML_JS(parsedJson);
  }
  
  renderTreeExplorer();
  renderTreeEditorPanel();
}

window.onload = function() {
  fetch('/debug')
    .then(r => r.json())
    .then(debug => {
      if (debug.typing_delay) {
        document.getElementById('web_typing_delay').value = debug.typing_delay;
        document.getElementById('lbl_web_delay').innerText = debug.typing_delay + 'ms';
      }
      if (debug.rotation !== undefined) {
        document.getElementById('web_rotation').value = debug.rotation;
      }
      
      // Vincula os escutadores para salvar em tempo real com debounce
      document.getElementById('web_typing_delay').addEventListener('input', queueLiveSave);
      document.getElementById('web_rotation').addEventListener('change', queueLiveSave);
    })
    .catch(err => console.warn("Modo Offline: Usando valores padrao."));

  fetch('/get-config')
    .then(response => {
      if (!response.ok) {
        throw new Error("API response error");
      }
      return response.json();
    })
    .then(data => {
      if (!data || Object.keys(data).length === 0) {
        loadDefaultMockupConfig();
      } else {
        initializeUI(data);
      }
    })
    .catch(error => {
      console.warn("Could not fetch config from ESP32 API, using offline mockups:", error);
      loadDefaultMockupConfig();
    });
};
)rawjs";

#endif
