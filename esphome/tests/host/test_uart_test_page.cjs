// SPDX-License-Identifier: GPL-3.0-or-later
const assert = require('node:assert/strict');
const {readFileSync} = require('node:fs');
const {join} = require('node:path');
const {test} = require('node:test');
const {runInNewContext} = require('node:vm');

const source = readFileSync(join(__dirname, '../../components/deye_firmware_upgrade/uart_test_page.h'), 'utf8')
  .match(/<script>([\s\S]*?)<\/script>/)[1];

const elements = new Map();
function element() {
  return {value:'', disabled:false, hidden:false, textContent:'', className:'', dataset:{},
    scrollTop:0, scrollHeight:0, addEventListener() {}};
}
const document = {
  getElementById(id) { if (!elements.has(id)) elements.set(id, element()); return elements.get(id); },
  querySelectorAll() { return []; },
};
const api = runInNewContext(source + '\n({formatSize, parseBytes, verdictState, hmiOutcome, logLine, update});', {
  document,
  fetch:async () => { throw Error('Offline test'); },
  setTimeout() { return 1; },
  clearTimeout() {},
});

const base = (extra = {}) => ({
  active:false, passed:false, message:'Idle.', error:'', id:0, baud:115200, esp_baud:0,
  direction:'tx', target:4096, greeting:false, returned_9600:false, esp_bytes:0, esp_wrong:0,
  esp_crc32:0, esp_ms:0, hmi_result:0, hmi_bytes:0, hmi_wrong:0, hmi_crc32:0, hmi_ms:0,
  hmi_max_gap_us:0, hmi_line_errors:0, hmi_overruns:0, hmi_ring_drops:0, ...extra,
});

test('payload size formatting and validation cover arbitrary lengths within bounds', () => {
  assert.equal(api.formatSize(1), '1 B');
  assert.equal(api.formatSize(1234), '1234 B');
  assert.equal(api.formatSize(4096), '4 KiB');
  assert.equal(api.formatSize(453632), '443 KiB');
  assert.equal(api.formatSize(1048576), '1 MiB');
  assert.equal(api.parseBytes('1'), 1);
  assert.equal(api.parseBytes(' 12345 '), 12345);
  assert.equal(api.parseBytes('1048576'), 1048576);
  for (const bad of ['', '0', '-1', '1048577', '1.5', '4096x', '0x100'])
    assert.throws(() => api.parseBytes(bad), undefined, bad);
});

test('idle, running, pass, and fail states map to distinct verdict banners', () => {
  assert.equal(api.verdictState(base()).state, 'idle');
  assert.equal(api.verdictState(base()).badge, 'IDLE');
  const running = api.verdictState(base({active:true, id:1, baud:576000, target:453632, message:'Testing logger UART.'}));
  assert.equal(running.state, 'running');
  assert.equal(running.badge, 'RUNNING');
  assert.match(running.metrics, /576000 baud.*443 KiB/);
  const pass = api.verdictState(base({id:0x1235, passed:true, baud:576000, esp_bytes:4096, esp_ms:80, message:'Verified at both ends.'}));
  assert.equal(pass.state, 'pass');
  assert.equal(pass.badge, 'PASS');
  assert.match(pass.metrics, /KiB\/s/);
  const fail = api.verdictState(base({id:0x1237, passed:false, baud:921600, message:'HMI reported UART line errors.'}));
  assert.equal(fail.state, 'fail');
  assert.equal(fail.badge, 'FAIL');
});

test('HMI outcome codes decode to readable labels', () => {
  assert.equal(api.hmiOutcome(1), 'Complete (1)');
  assert.equal(api.hmiOutcome(3), 'Corrupt (3)');
  assert.equal(api.hmiOutcome(6), 'Wrong echo (6)');
  assert.equal(api.hmiOutcome(99), 'Unknown (99)');
});

test('UI renders green PASS, red FAIL, unsigned hex CRC32, error flags, and deduplicated log', () => {
  api.update(base());
  assert.equal(elements.get('verdict').dataset.state, 'idle');
  assert.equal(elements.get('results').hidden, true);
  assert.equal(elements.get('run').disabled, false);

  const ok = base({
    id:0x00ab, passed:true, baud:460800, esp_baud:460800, direction:'rx', target:1234,
    greeting:true, returned_9600:true, esp_bytes:1234, esp_crc32:0x8f9d1064, esp_ms:32,
    hmi_result:1, hmi_bytes:1234, hmi_crc32:0x8f9d1064, hmi_ms:30, hmi_max_gap_us:210,
    message:'Verified at both ends.',
  });
  api.update(ok);
  assert.equal(elements.get('verdict').dataset.state, 'pass');
  assert.equal(elements.get('badge').textContent, 'PASS');
  assert.equal(elements.get('results').hidden, false);
  assert.equal(elements.get('espCrc').textContent, '0x8f9d1064');
  assert.equal(elements.get('hmiCrc').textContent, '0x8f9d1064');
  assert.equal(elements.get('espCrc').className, '');
  assert.equal(elements.get('hmiFraming').className, '');
  const logAfterFirst = elements.get('terminal').textContent;
  assert.match(logAfterFirst, /PASS\s+#00ab\s+460800\s+RX\s+1234 B/);
  api.update(ok);
  assert.equal(elements.get('terminal').textContent, logAfterFirst);

  api.update(base({
    id:0x00ad, passed:false, baud:921600, esp_baud:921600, direction:'tx', target:4096,
    greeting:true, returned_9600:true, esp_bytes:4096, esp_crc32:0x8f9d1064, esp_ms:46,
    hmi_result:3, hmi_bytes:4010, hmi_wrong:12, hmi_crc32:0x12345678, hmi_ms:45,
    hmi_max_gap_us:150, hmi_line_errors:7, message:'HMI reported UART line errors.',
  }));
  assert.equal(elements.get('verdict').dataset.state, 'fail');
  assert.equal(elements.get('badge').textContent, 'FAIL');
  assert.equal(elements.get('hmiBytes').className, 'bad');
  assert.equal(elements.get('hmiWrong').className, 'bad');
  assert.equal(elements.get('espCrc').className, 'bad');
  assert.equal(elements.get('hmiCrc').className, 'bad');
  assert.equal(elements.get('hmiFraming').className, 'bad');
  assert.match(elements.get('terminal').textContent, /FAIL\s+#00ad\s+921600\s+TX\s+4 KiB/);
});
