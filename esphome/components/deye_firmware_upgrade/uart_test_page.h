// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace esphome::deye_firmware_upgrade
{
static constexpr char UART_TEST_PAGE_HTML[] = R"HTML(<!doctype html>
<html lang="en">
  <head>
    <meta charset="utf-8">
    <meta name="viewport" content="width=device-width,initial-scale=1">
    <title>Logger UART test</title>
    <style>
      body { margin: 1em; max-width: 80em; }
      fieldset { margin: 1em 0; }
      button { margin: .15em; }
      input, select { font: inherit; }
      .fields { display: flex; flex-wrap: wrap; gap: .75em; align-items: end; }
      .fields label { display: flex; flex-direction: column; gap: .2em; }
      .number { width: 8em; }
      #error { color: #a00; white-space: pre-wrap; }
      #error:empty { display: none; }
      #verdict { display: flex; align-items: center; gap: 1em; flex-wrap: wrap; margin: 1em 0; padding: .75em 1em; border: 2px solid #888; background: #f4f4f4; }
      #badge { font-size: 2.5em; font-weight: bold; letter-spacing: .04em; line-height: 1; min-width: 3.5em; }
      #verdict[data-state="pass"] { border-color: #157347; background: #d1e7dd; color: #0a3622; }
      #verdict[data-state="fail"] { border-color: #b02a37; background: #f8d7da; color: #58151c; }
      #verdict[data-state="running"] { border-color: #666; background: #eee; color: #222; }
      .tables { display: flex; flex-wrap: wrap; gap: 1.5em; align-items: start; }
      .table { overflow-x: auto; }
      table { border-collapse: collapse; font-variant-numeric: tabular-nums; }
      th, td { padding: .35em .8em; border: 1px solid #aaa; text-align: right; }
      th:first-child, td:first-child { text-align: left; }
      thead { background: #eee; }
      .bad { color: #a00; font-weight: bold; }
      pre { overflow: auto; }
      #terminal { height: 12em; min-height: 5em; resize: vertical; white-space: pre-wrap; overflow-wrap: anywhere; padding: .75em; background: #171717; color: #eee; border: 1px solid #666; }
      details { margin: 1em 0; }
    </style>
  </head>
  <body>
    <h1>Logger UART test</h1>
    <p>
      <a href="/">ESPHome</a> | <a href="/firmware">Firmware</a> | <a href="/memory">Memory console</a> | <a href="/modbus">Modbus console</a>
    </p>
    <p id="error" role="alert"></p>
    <fieldset>
      <legend>Parameters</legend>
      <form id="testForm">
        <div class="fields">
          <label>
            Baud rate
            <select id="baud" name="baud">
              <option value="115200">115200</option>
              <option value="153600">153600</option>
              <option value="230400">230400</option>
              <option value="307200">307200</option>
              <option value="460800">460800</option>
              <option value="576000">576000</option>
              <option value="921600">921600</option>
              <option value="1000000">1000000</option>
              <option value="1500000">1500000</option>
              <option value="2000000">2000000</option>
              <option value="2500000">2500000</option>
            </select>
          </label>
          <label>
            Direction
            <select id="direction" name="direction">
              <option value="tx">Logger → HMI (TX)</option>
              <option value="rx">HMI → Logger (RX)</option>
            </select>
          </label>
          <label>
            Payload (bytes)
            <input id="bytes" name="bytes" type="number" min="1" max="1048576" step="1" value="4096" required class="number">
          </label>
          <button id="run" type="submit" disabled>Run test</button>
        </div>
        <p>
          Presets:
          <button type="button" class="preset" data-bytes="4096">4 KiB</button>
          <button type="button" class="preset" data-bytes="65536">64 KiB</button>
          <button type="button" class="preset" data-bytes="453632">443 KiB (C05E)</button>
          <button type="button" class="preset" data-bytes="1048576">1 MiB</button>
        </p>
        <p>
          Inverter polling pauses while a test runs and resumes once both ends return to 9600 baud.
        </p>
      </form>
    </fieldset>
    <div id="verdict" data-state="idle" role="status">
      <span id="badge">IDLE</span>
      <div>
        <strong id="summary">Connecting…</strong><br>
        <span id="metrics">—</span>
      </div>
    </div>
    <div id="results" hidden>
      <h2>Latest result</h2>
      <div class="tables">
        <div class="table">
          <table>
            <thead>
              <tr>
                <th scope="col">Transfer</th>
                <th scope="col">ESP32</th>
                <th scope="col">HMI</th>
              </tr>
            </thead>
            <tbody>
              <tr>
                <th scope="row">Bytes</th>
                <td id="espBytes">—</td>
                <td id="hmiBytes">—</td>
              </tr>
              <tr>
                <th scope="row">Mismatches</th>
                <td id="espWrong">—</td>
                <td id="hmiWrong">—</td>
              </tr>
              <tr>
                <th scope="row">CRC32</th>
                <td id="espCrc">—</td>
                <td id="hmiCrc">—</td>
              </tr>
              <tr>
                <th scope="row">Duration</th>
                <td id="espDuration">—</td>
                <td id="hmiDuration">—</td>
              </tr>
            </tbody>
          </table>
        </div>
        <div class="table">
          <table>
            <thead>
              <tr>
                <th scope="col">Link &amp; HMI receiver</th>
                <th scope="col">Value</th>
              </tr>
            </thead>
            <tbody>
              <tr>
                <th scope="row">Run ID</th>
                <td id="runId">—</td>
              </tr>
              <tr>
                <th scope="row">ESP actual baud</th>
                <td id="espBaud">—</td>
              </tr>
              <tr>
                <th scope="row">High-speed greeting</th>
                <td id="greeting">—</td>
              </tr>
              <tr>
                <th scope="row">Returned to 9600</th>
                <td id="returned">—</td>
              </tr>
              <tr>
                <th scope="row">HMI outcome</th>
                <td id="hmiResult">—</td>
              </tr>
              <tr>
                <th scope="row">HMI max RX IRQ gap</th>
                <td id="hmiGap">—</td>
              </tr>
              <tr>
                <th scope="row">HMI line errors</th>
                <td id="hmiFraming">—</td>
              </tr>
              <tr>
                <th scope="row">HMI RX overruns</th>
                <td id="hmiOverruns">—</td>
              </tr>
              <tr>
                <th scope="row">HMI ring drops</th>
                <td id="hmiDrops">—</td>
              </tr>
            </tbody>
          </table>
        </div>
      </div>
    </div>
    <h2>Session log</h2>
    <pre id="terminal" role="log" tabindex="0" aria-label="UART test log">The latest result is retained on the ESP32 until the next test or restart.</pre>
    <button id="clearLog" type="button">Clear log</button>
    <details>
      <summary>Raw status JSON</summary>
      <pre id="raw">—</pre>
    </details>
    <p><a href="/uart-test/status">Test status JSON</a></p>
    <noscript>This page requires JavaScript.</noscript>
    <script>
'use strict';
const $ = id => document.getElementById(id);
const hex = (n, digits = 8) => (n >>> 0).toString(16).padStart(digits, '0');
const OUTCOMES = ['Idle', 'Complete', 'No start', 'Corrupt', 'Timeout', 'Speed error', 'Wrong echo'];
let state = null, busy = false, revision = 0, logged = 0, timer = null, pollError = false;
function formatSize(bytes) {
  if (bytes >= 1048576 && bytes % 1048576 === 0) return `${bytes / 1048576} MiB`;
  if (bytes >= 1024 && bytes % 1024 === 0) return `${bytes / 1024} KiB`;
  return `${bytes} B`;
}
function parseBytes(text) {
  text = String(text).trim();
  if (!/^[0-9]+$/.test(text)) throw Error('Payload must be a decimal byte count.');
  const n = Number(text);
  if (!Number.isInteger(n) || n < 1 || n > 1048576) throw Error('Payload must be between 1 and 1048576 bytes.');
  return n;
}
function formatDuration(bytes, ms) {
  if (!bytes && !ms) return '—';
  return ms > 0 ? `${ms} ms (${(bytes / 1024 * 1000 / ms).toFixed(1)} KiB/s)` : `${ms} ms`;
}
function hmiOutcome(code) {
  return OUTCOMES[code] ? `${OUTCOMES[code]} (${code})` : `Unknown (${code})`;
}
function verdictState(s) {
  const dir = s.direction === 'rx' ? 'HMI → Logger (RX)' : 'Logger → HMI (TX)';
  if (s.active) {
    return {
      state: 'running',
      badge: 'RUNNING',
      summary: s.message,
      metrics: `#${hex(s.id, 4)} · ${s.baud} baud · ${dir} · ${formatSize(s.target)}`,
    };
  }
  if (!s.id) {
    return { state: 'idle', badge: 'IDLE', summary: s.message, metrics: 'No test run yet.' };
  }
  const rate = s.esp_bytes && s.esp_ms > 0 ? ` · ${formatDuration(s.esp_bytes, s.esp_ms)}` : '';
  return {
    state: s.passed ? 'pass' : 'fail',
    badge: s.passed ? 'PASS' : 'FAIL',
    summary: s.message,
    metrics: `#${hex(s.id, 4)} · ${s.baud} baud · ${dir} · ${formatSize(s.target)}${rate}`,
  };
}
function logLine(s) {
  const tag = s.passed ? 'PASS' : 'FAIL';
  const dir = s.direction === 'rx' ? 'RX' : 'TX';
  const size = formatSize(s.target);
  const errs = `${s.hmi_line_errors}/${s.hmi_overruns}/${s.hmi_ring_drops}`;
  return `${tag}  #${hex(s.id, 4)}  ${String(s.baud).padStart(7)}  ${dir}  ${size.padStart(7)}  esp=${s.esp_bytes}B/${s.esp_ms}ms  hmi=${s.hmi_bytes}B/${s.hmi_ms}ms  gap=${s.hmi_max_gap_us}us  err=${errs}  ${s.message}`;
}
function cell(id, text, bad = false) {
  const el = $(id);
  el.textContent = text;
  el.className = bad ? 'bad' : '';
}
function controls() {
  $('run').disabled = busy || !state || state.active;
}
function update(s) {
  state = s;
  controls();
  const v = verdictState(s);
  $('verdict').dataset.state = v.state;
  $('badge').textContent = v.badge;
  $('summary').textContent = v.summary;
  $('metrics').textContent = v.metrics;
  $('raw').textContent = JSON.stringify(s, null, 2);
  const showResults = !s.active && s.id !== 0;
  $('results').hidden = !showResults;
  if (showResults) {
    const crcMismatch = s.esp_bytes > 0 && s.hmi_bytes > 0 && s.esp_crc32 !== s.hmi_crc32;
    cell('espBytes', `${s.esp_bytes} / ${s.target}`, s.esp_bytes !== s.target);
    cell('hmiBytes', s.returned_9600 ? `${s.hmi_bytes} / ${s.target}` : '—',
         s.returned_9600 && s.hmi_bytes !== s.target);
    cell('espWrong', String(s.esp_wrong), s.esp_wrong !== 0);
    cell('hmiWrong', s.returned_9600 ? String(s.hmi_wrong) : '—', s.returned_9600 && s.hmi_wrong !== 0);
    cell('espCrc', s.esp_bytes ? '0x' + hex(s.esp_crc32) : '—', crcMismatch);
    cell('hmiCrc', s.returned_9600 && s.hmi_bytes ? '0x' + hex(s.hmi_crc32) : '—', crcMismatch);
    cell('espDuration', formatDuration(s.esp_bytes, s.esp_ms));
    cell('hmiDuration', s.returned_9600 ? formatDuration(s.hmi_bytes, s.hmi_ms) : '—');
    cell('runId', '0x' + hex(s.id, 4));
    cell('espBaud', s.esp_baud ? `${s.esp_baud} (requested ${s.baud})` : `— (requested ${s.baud})`);
    cell('greeting', s.greeting ? 'OK' : 'Missing or corrupt', !s.greeting);
    cell('returned', s.returned_9600 ? 'Yes' : 'No', !s.returned_9600);
    cell('hmiResult', s.returned_9600 ? hmiOutcome(s.hmi_result) : '—',
         s.returned_9600 && s.hmi_result !== 1);
    cell('hmiGap', s.returned_9600 ? `${s.hmi_max_gap_us} µs` : '—');
    cell('hmiFraming', s.returned_9600 ? String(s.hmi_line_errors) : '—',
         s.returned_9600 && s.hmi_line_errors !== 0);
    cell('hmiOverruns', s.returned_9600 ? String(s.hmi_overruns) : '—',
         s.returned_9600 && s.hmi_overruns !== 0);
    cell('hmiDrops', s.returned_9600 ? String(s.hmi_ring_drops) : '—',
         s.returned_9600 && s.hmi_ring_drops !== 0);
  }
  if (s.id && !s.active && logged !== s.id) {
    logged = s.id;
    const el = $('terminal');
    el.textContent = (el.textContent ? el.textContent + '\n' : '') + logLine(s);
    el.textContent = el.textContent.slice(-24000);
    el.scrollTop = el.scrollHeight;
  }
}
async function api(action, args) {
  const response = await fetch('/uart-test/' + action,
    args === undefined ? {cache:'no-store'} : {method:'POST', body:new URLSearchParams(args)});
  const result = await response.json();
  if (!response.ok || result.error) throw Error(result.error || `HTTP ${response.status}`);
  return result;
}
function schedule(ms) {
  clearTimeout(timer);
  timer = setTimeout(poll, ms);
}
async function poll() {
  try {
    if (!busy) {
      const requestRevision = revision, s = await api('status');
      if (requestRevision === revision && !busy) {
        if (pollError) { $('error').textContent = ''; pollError = false; }
        update(s);
      }
    }
  } catch (error) {
    pollError = true;
    $('error').textContent = error.message || String(error);
  }
  schedule(state && state.active ? 500 : 2000);
}
$('testForm').addEventListener('submit', async event => {
  event.preventDefault();
  $('error').textContent = '';
  pollError = false;
  if (busy || (state && state.active)) return;
  let bytes;
  try { bytes = parseBytes($('bytes').value); }
  catch (error) { $('error').textContent = error.message || String(error); return; }
  busy = true;
  ++revision;
  controls();
  try {
    update(await api('start', {
      baud: $('baud').value,
      direction: $('direction').value,
      bytes,
    }));
  } catch (error) {
    $('error').textContent = error.message || String(error);
  } finally {
    busy = false;
    controls();
    schedule(state && state.active ? 500 : 2000);
  }
});
document.querySelectorAll('.preset').forEach(button => button.addEventListener('click', () => {
  $('bytes').value = button.dataset.bytes;
}));
$('clearLog').addEventListener('click', () => { $('terminal').textContent = ''; });
poll();
    </script>
  </body>
</html>)HTML";
} // namespace esphome::deye_firmware_upgrade
