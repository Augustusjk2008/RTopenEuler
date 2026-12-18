/* RK1 real-time bench desktop UI: forms, live progress over SSE, results and history.
   Plain DOM APIs only (no replaceChildren/:has); Chart.js 4 sets the browser baseline. */
(function () {
  'use strict';
  const TOKEN = document.querySelector('meta[name="rtb-token"]').content;
  const $ = (id) => document.getElementById(id);
  function h(tag, attrs) {
    const el = document.createElement(tag);
    const a = attrs || {};
    Object.keys(a).forEach((k) => {
      const v = a[k];
      if (v == null || v === false) return;
      if (k === 'class') el.className = v;
      else if (k === 'text') el.textContent = v;
      else if (k.indexOf('on') === 0) el.addEventListener(k.slice(2), v);
      else el.setAttribute(k, v === true ? '' : v);
    });
    for (let i = 2; i < arguments.length; i++) add(el, arguments[i]);
    return el;
  }
  function add(el, kid) {
    if (kid == null || kid === false) return;
    if (Array.isArray(kid)) { kid.forEach((k) => add(el, k)); return; }
    el.appendChild(kid instanceof Node ? kid : document.createTextNode(String(kid)));
  }
  function clear(el) { while (el.firstChild) el.removeChild(el.firstChild); return el; }
  function fill(el) { clear(el); for (let i = 1; i < arguments.length; i++) add(el, arguments[i]); return el; }

  const nf0 = new Intl.NumberFormat('zh-CN', { maximumFractionDigits: 0 });
  const nf1 = new Intl.NumberFormat('zh-CN', { maximumFractionDigits: 1 });
  const num = (v) => (v == null ? '—' : v >= 100 ? nf0.format(v) : nf1.format(v));
  const us = (v) => (v == null ? '—' : v >= 1000 ? nf1.format(v / 1000) + ' ms' : num(v) + ' µs');
  const short = (v) => (v == null ? '—' : v >= 10000 ? nf1.format(v / 1000) + 'ms' : num(v));
  function dur(s) {
    if (s == null || !isFinite(s)) return '—';
    s = Math.max(0, Math.round(s));
    const hh = Math.floor(s / 3600), mm = Math.floor((s % 3600) / 60), ss = s % 60;
    return hh ? `${hh} 小时 ${mm} 分` : mm ? `${mm} 分 ${ss} 秒` : `${ss} 秒`;
  }
  async function api(path, body) {
    const r = await fetch(path, {
      method: body ? 'POST' : 'GET',
      headers: body ? { 'Content-Type': 'application/json', 'X-RTBench-Token': TOKEN } : {},
      body: body ? JSON.stringify(body) : undefined,
    });
    let data = {};
    try { data = await r.json(); } catch (e) { data = {}; }
    if (!r.ok) throw new Error(data.error || `请求失败（${r.status}）`);
    return data;
  }

  // ------------------------------------------------------------------ catalog
  const SCEN = [
    ['idle', '空载', '对照基线，总会测量'], ['idle-nodeep', '空载·禁深睡', '空载，同时用 PM QoS 阻止 CPU 进入深度睡眠'],
    ['cpu', 'CPU 计算', '每个压力核一个计算进程'], ['memory', '内存带宽', '持续复制大于末级缓存的缓冲区'],
    ['sched', '调度切换', '线程对经管道往返交接'], ['udp', '网络协议栈', '127.0.0.1 上收发 UDP 报文'],
    ['disk', 'eMMC 读写', '写入、同步、读回 /data 上的临时文件'], ['mixed', '综合压力', '以上五类同时运行'], ['burst', '间歇突发', '五类压力按 0.5 秒节奏开关'],
  ];
  const BACK = [
    ['hard', '硬中断', '内核 hrtimer 硬中断回调：中断与定时器硬件路径'],
    ['soft', '内核软定时器', '内核软 hrtimer；定时器软中断线程（ktimers 或 ksoftirqd）在测试期间提升为实时线程'],
    ['rt', '实时线程', 'SCHED_FIFO 线程用 clock_nanosleep 唤醒（应用推荐写法）'],
    ['timerfd', 'timerfd', 'SCHED_FIFO 线程读 timerfd；定时器软中断线程同样提升'],
  ];
  const PERIODS = [250, 500, 1000, 2000];
  const PRESETS = {
    quick: { scenarios: ['idle', 'cpu', 'memory'], backends: ['hard', 'rt'], periods: [1000], seconds: 10, repeats: 1 },
    standard: { scenarios: SCEN.map((s) => s[0]), backends: ['hard', 'soft', 'rt'], periods: [1000], seconds: 30, repeats: 1 },
    full: { scenarios: SCEN.map((s) => s[0]), backends: ['hard', 'soft', 'rt', 'timerfd'], periods: [500, 1000], seconds: 60, repeats: 2 },
  };
  const STAGES = [['connecting', '连接'], ['checking', '检查'], ['uploading', '上传'], ['running', '运行'], ['downloading', '取回'], ['analyzing', '分析'], ['done', '完成']];
  const sLabel = (k) => (SCEN.find((s) => s[0] === k) || [k, k])[1];
  const bLabel = (k) => (BACK.find((s) => s[0] === k) || [k, k])[1];

  function chips(container, items, checked, opts) {
    clear(container);
    items.forEach(([k, label, desc]) => {
      const locked = opts && opts.locked === k;
      const input = h('input', { type: 'checkbox', value: String(k), checked: checked.indexOf(k) >= 0 || locked ? true : null, disabled: locked ? true : null });
      const chip = h('label', { class: 'chip' + (input.checked ? ' on' : '') + (locked ? ' locked' : ''), title: desc || '' }, input, label);
      input.addEventListener('change', () => { chip.classList.toggle('on', input.checked); markCustom(); estimate(); });
      container.appendChild(chip);
    });
  }
  const picked = (id) => Array.prototype.map.call($(id).querySelectorAll('input:checked'), (i) => i.value);

  function applyPreset(name) {
    const p = PRESETS[name];
    chips($('scenarios'), SCEN, p.scenarios, { locked: 'idle' });
    chips($('backends'), BACK, p.backends);
    chips($('periods'), PERIODS.map((x) => [x, `${x} µs`]), p.periods);
    $('seconds').value = p.seconds;
    $('repeats').value = p.repeats;
    Array.prototype.forEach.call(document.querySelectorAll('#presets button'), (b) => b.setAttribute('aria-pressed', String(b.dataset.preset === name)));
    estimate();
  }
  function markCustom() { Array.prototype.forEach.call(document.querySelectorAll('#presets button'), (b) => b.setAttribute('aria-pressed', 'false')); }

  function plan() {
    const sc = picked('scenarios');
    if (sc.indexOf('idle') < 0) sc.unshift('idle');
    return {
      scenarios: sc, backends: picked('backends'), periods_us: picked('periods').map(Number),
      seconds: +$('seconds').value, repeats: +$('repeats').value, budget_us: +$('budget').value || 0,
      probe_warmup_ms: +$('probe-warmup').value || 0,
      cpus: $('cpus').value.trim() || 'all', load_cpus: $('load-cpus').value.trim() || 'auto', warmup_s: +$('warmup').value,
      priority: +$('priority').value, soft_priority: +$('soft-priority').value, memory_mib: +$('memory').value, label: $('label').value.trim(),
    };
  }
  function estimate() {
    const p = plan();
    const n = p.scenarios.length * p.backends.length * p.periods_us.length * Math.max(1, p.repeats);
    const secs = n * ((p.seconds || 0) + (p.warmup_s || 0) + (p.probe_warmup_ms || 0) / 1000 + 3) + 30;
    $('estimate').textContent = n ? `${n} 个工况，约 ${dur(secs)}` : '请至少选择一种测量路径和周期';
    $('estimate-detail').textContent = n ? `${p.scenarios.length} 种工况 × ${p.backends.length} 种路径 × ${p.periods_us.length} 种周期 × ${p.repeats} 轮，每个工况 ${p.seconds} 秒` : '';
    $('btn-start').disabled = !n;
    savePrefs();
  }
  function ssh() {
    const key = $('auth-seg').dataset.auth === 'key';
    return { host: $('host').value.trim(), port: +$('port').value || 22, username: $('user').value.trim() || 'root',
      password: key ? '' : $('password').value, key_path: key ? $('key').value.trim() : '', passphrase: key ? $('passphrase').value : '',
      accept_new_host_key: $('accept-key').checked };
  }
  const FIELDS = [['seconds', 'seconds'], ['repeats', 'repeats'], ['budget', 'budget_us'], ['probe-warmup', 'probe_warmup_ms'], ['cpus', 'cpus'],
    ['load-cpus', 'load_cpus'], ['warmup', 'warmup_s'], ['priority', 'priority'], ['soft-priority', 'soft_priority'], ['memory', 'memory_mib'], ['label', 'label']];
  function savePrefs() {
    try {
      localStorage.setItem('rtb-prefs', JSON.stringify({ v: 2, host: $('host').value, port: $('port').value, user: $('user').value,
        auth: $('auth-seg').dataset.auth, key: $('key').value, plan: plan() }));
    } catch (e) { /* private mode */ }
  }
  function loadPrefs() {
    let p = null;
    try { p = JSON.parse(localStorage.getItem('rtb-prefs') || 'null'); } catch (e) { p = null; }
    applyPreset('standard');
    if (!p) { $('host').value = '192.168.137.100'; return; }
    $('host').value = p.host || '192.168.137.100'; $('port').value = p.port || 22; $('user').value = p.user || 'root'; $('key').value = p.key || '';
    setAuth(p.auth || 'password');
    if (p.plan) {
      const pl = p.plan;
      chips($('scenarios'), SCEN, pl.scenarios || [], { locked: 'idle' });
      chips($('backends'), BACK, pl.backends || []);
      chips($('periods'), PERIODS.map((x) => [x, `${x} µs`]), pl.periods_us || [1000]);
      FIELDS.forEach(([id, k]) => { if (pl[k] != null) $(id).value = pl[k]; });
      // Saved before 1.3.0, where stress on "all" left isolated CPUs out: that is "auto" now.
      if (!p.v && pl.load_cpus === 'all') $('load-cpus').value = 'auto';
      const same = (a, b) => JSON.stringify(a) === JSON.stringify(b);
      const match = Object.keys(PRESETS).find((k) => { const v = PRESETS[k]; return same(v.scenarios, pl.scenarios) && same(v.backends, pl.backends) && same(v.periods, pl.periods_us) && v.seconds === pl.seconds && v.repeats === pl.repeats; });
      Array.prototype.forEach.call(document.querySelectorAll('#presets button'), (b) => b.setAttribute('aria-pressed', String(!!match && b.dataset.preset === match)));
    }
    estimate();
  }
  function setAuth(kind) {
    $('auth-seg').dataset.auth = kind;
    Array.prototype.forEach.call($('auth-seg').querySelectorAll('button'), (b) => b.setAttribute('aria-pressed', String(b.dataset.auth === kind)));
    $('f-password').hidden = kind !== 'password';
    $('f-key').hidden = $('f-pass').hidden = kind !== 'key';
  }

  // ------------------------------------------------------------------ theme & colors
  function cssVar(n) { return getComputedStyle(document.documentElement).getPropertyValue(n).trim(); }
  function isDark() {
    const t = document.documentElement.getAttribute('data-theme');
    if (t) return t === 'dark';
    return !!(window.matchMedia && window.matchMedia('(prefers-color-scheme: dark)').matches);
  }
  function applyTheme(t) {
    if (t === 'auto') document.documentElement.removeAttribute('data-theme');
    else document.documentElement.setAttribute('data-theme', t);
    try { localStorage.setItem('rtb-theme', t); } catch (e) { /* ignore */ }
    if (live.chart) { live.chart.destroy(); live.chart = null; drawLive(); }
    repaintHeat();
  }
  const HEAT = ['#cce3fd', '#b6d5f8', '#9dc8f7', '#84b9f3', '#6aabf1', '#519ced', '#338ced', '#257de0', '#2370cd', '#1b64be', '#1757ac', '#0f4a96', '#0e3d7e'];
  // One fixed log scale for the whole run (5 µs .. 5 ms), so colors stay comparable between cases.
  function heatStyle(v) {
    if (v == null || !(v > 0)) return '';
    let t = (Math.log10(v) - Math.log10(5)) / 3;
    t = Math.min(1, Math.max(0, t));
    const ramp = isDark() ? HEAT.slice().reverse() : HEAT;
    const fillc = ramp[Math.round(t * (ramp.length - 1))];
    const r = parseInt(fillc.slice(1, 3), 16), g = parseInt(fillc.slice(3, 5), 16), b = parseInt(fillc.slice(5, 7), 16);
    const lum = (0.2126 * r + 0.7152 * g + 0.0722 * b) / 255;
    return `background:${fillc};color:${lum > 0.55 ? '#0b0b0b' : '#ffffff'}`;
  }
  function repaintHeat() {
    Array.prototype.forEach.call(document.querySelectorAll('[data-heat]'), (el) => { el.setAttribute('style', heatStyle(+el.dataset.heat)); });
  }

  // ------------------------------------------------------------------ views
  function show(view) {
    ['setup', 'run', 'result', 'history'].forEach((v) => { $('view-' + v).hidden = v !== view; });
    window.scrollTo(0, 0);
  }

  // ------------------------------------------------------------------ probe & start
  async function probe() {
    $('probe-status').textContent = '正在连接…';
    $('btn-probe').disabled = true;
    $('probe-result').hidden = true;
    try {
      const r = await api('/api/probe', { ssh: ssh() });
      const box = $('probe-result');
      if (!r.ok) {
        fill(box, h('h4', {}, h('span', { class: 'badge critical' }, h('span', { class: 'dot' }), '连接失败')), h('div', { text: r.error }));
      } else {
        const b = r.board;
        const parts = (b.cpu_parts || '').replace(/0xd05/g, 'Cortex-A55').replace(/0xd0b/g, 'Cortex-A76').replace(/;\s*$/, '').replace(/;/g, '，').trim();
        fill(box, h('h4', {}, h('span', { class: 'badge good' }, h('span', { class: 'dot' }), '连接成功'), b.model || ''),
          h('dl', { class: 'kv' },
            h('dt', { text: '内核' }), h('dd', { text: `${b.kernel_release} ${b.kernel_version}` }),
            h('dt', { text: 'CPU' }), h('dd', { text: `${b.nproc || '?'} 个（${parts}）` }),
            h('dt', { text: '隔离核' }), h('dd', { text: b.isolated ? `CPU ${b.isolated}${b.nohz_full ? `；nohz_full ${b.nohz_full}` : ''}` : '无' }),
            h('dt', { text: '/data 剩余' }), h('dd', { text: `${nf0.format(b.data_free_mb)} MB` }),
            h('dt', { text: '睡眠管理' }), h('dd', { text: b.cpuidle_driver || 'none' }),
            h('dt', { text: '内核调试选项' }), h('dd', { text: kdebug(b.kconfig_debug) }),
            h('dt', { text: '测量模块' }), h('dd', {}, b.module_compatible || b.module_present
              ? h('span', { class: 'badge good' }, h('span', { class: 'dot' }), b.module_present ? '已加载' : '与板上内核匹配')
              : h('span', { class: 'badge warning' }, h('span', { class: 'dot' }), '与板上内核不同：只测实时线程路径，不标记睡眠状态'))));
      }
      box.hidden = false;
      $('probe-status').textContent = '';
    } catch (e) {
      $('probe-status').textContent = e.message;
    } finally {
      $('btn-probe').disabled = false;
    }
  }
  function kdebug(d) {
    if (!d) return '无法读取内核配置';
    const all = d.heavy.concat(d.light);
    return all.length ? `${all.length} 项：${all.join('、')}` : '没有有运行开销的调试选项';
  }
  async function start() {
    $('start-error').textContent = '';
    const s = ssh();
    if (!s.host) { $('start-error').textContent = '请填写板子地址'; return; }
    if (!s.password && !s.key_path) { $('start-error').textContent = '请填写密码或私钥文件路径'; return; }
    $('btn-start').disabled = true;
    try {
      await api('/api/start', { ssh: s, plan: plan() });
      $('password').value = '';
      resetRun();
      show('run');
      listen(0);
    } catch (e) {
      $('start-error').textContent = e.message;
    } finally {
      $('btn-start').disabled = false;
    }
  }

  // ------------------------------------------------------------------ live run state
  const live = {};
  function resetRun() {
    if (live.chart) live.chart.destroy();
    Object.assign(live, { groups: {}, chart: null, secs: [], series: {}, mode: 'nd', cases: 0, done: 0, caseSec: 0, caseTotal: 1, started: null,
      lastLoad: null, lastTs: null, stats: {}, current: null, report: null, failed: false, partial: false, plan: null,
      cells: {}, mx: {}, idleRef: {}, logLines: 0, linksDown: {} });
    $('link-indicator').hidden = true;
    clear($('log'));
    $('log-count').textContent = '';
    clear($('done-table').tHead);
    clear($('done-table').tBodies[0]);
    clear($('live-stats'));
    clear($('live-sys'));
    clear($('live-legend'));
    clear($('matrix'));
    $('done-count').textContent = '';
    $('overall-bar').style.width = '0';
    $('case-bar').style.width = '0';
    $('overall-text').textContent = '准备中…';
    $('eta').textContent = '';
    $('cur-desc').textContent = '等待板上开始测试…';
    $('case-text').textContent = '';
    $('run-host').textContent = '';
    $('btn-stop').disabled = false;
    $('run-title').textContent = '测试进行中';
    renderStepper('connecting');
  }
  let lastStage = 'connecting';
  function renderStepper(stage, failed) {
    const ol = clear($('stepper'));
    const idx = STAGES.findIndex((s) => s[0] === stage);
    STAGES.forEach(([, label], i) => {
      let cls = i < idx ? 'done' : i === idx ? 'active' : '';
      if (failed && i === idx) cls = 'failed';
      if (stage === 'done') cls = 'done';
      ol.appendChild(h('li', { class: cls, text: label }));
    });
  }
  function log(msg, level, ts) {
    const t = new Date((ts || Date.now() / 1000) * 1000).toLocaleTimeString('zh-CN', { hour12: false });
    const box = $('log');
    const atBottom = box.scrollTop + box.clientHeight >= box.scrollHeight - 20;
    box.appendChild(h('div', { class: level || '' }, h('span', { class: 't', text: t }), msg));
    if (atBottom) box.scrollTop = box.scrollHeight;
    live.logLines = (live.logLines || 0) + 1;
    $('log-count').textContent = `（${live.logLines} 条）`;
    if (level === 'error') $('log-box').open = true;
  }
  const groupNames = () => Object.keys(live.groups);

  // ---------- matrix: scenarios × (backend, period)
  function buildMatrix(pl) {
    const t = clear($('matrix'));
    const cols = [];
    (pl.backends || []).forEach((b) => (pl.periods_us || []).forEach((p) => cols.push([b, p])));
    const multi = (pl.periods_us || []).length > 1;
    t.appendChild(h('thead', {}, h('tr', {}, h('th', { text: '' }), cols.map(([b, p]) => h('th', { text: multi ? `${bLabel(b)} ${p}` : bLabel(b), title: `${bLabel(b)}，周期 ${p} µs` })))));
    const body = h('tbody');
    live.mx = {};
    (pl.scenarios || []).forEach((sc) => {
      const tr = h('tr', {}, h('th', { text: sLabel(sc) }));
      cols.forEach(([b, p]) => {
        const td = h('td', { text: '·' });
        live.mx[`${sc}|${b}|${p}`] = { td, values: [] };
        tr.appendChild(td);
      });
      body.appendChild(tr);
    });
    t.appendChild(body);
  }
  function matrixRunning(ev) {
    Object.keys(live.mx).forEach((k) => live.mx[k].td.classList.remove('run'));
    const m = live.mx[`${ev.scenario}|${ev.backend}|${ev.period_us}`];
    if (m) { m.td.classList.add('run'); if (!m.values.length) m.td.textContent = '…'; }
  }
  function matrixDone(c, ev) {
    const m = live.mx[`${c.scenario}|${c.backend}|${c.period_us}`];
    if (!m) return;
    m.td.classList.remove('run');
    if (ev.status === 'failed') { m.td.className = 'fail'; m.td.textContent = '失败'; m.td.title = ev.error || ''; return; }
    const gs = ev.groups || {};
    let worst = null, spike = false;
    const lines = [];
    Object.keys(gs).forEach((g) => {
      const x = gs[g];
      if (!x.samples) return;
      if (worst == null || x.max_nodeep_us > worst) worst = x.max_nodeep_us;
      const ref = x.nd_p999_us != null ? x.nd_p999_us : x.p999_us;
      if (x.max_nodeep_us > Math.max(5 * ref, ref + 50)) spike = true;
      lines.push(`${g} 核：P99.9 ${num(ref)} µs，最大 ${num(x.max_nodeep_us)} µs`);
    });
    m.values.push({ repeat: c.repeat, worst, spike, lines });
    const best = m.values.reduce((a, v) => (v.worst != null && (a == null || v.worst > a.worst) ? v : a), null);
    if (!best) { m.td.textContent = '—'; return; }
    fill(m.td, short(best.worst), best.spike ? h('span', { class: 'spike-mark', text: '▲' }) : null);
    m.td.dataset.heat = best.worst;
    m.td.setAttribute('style', heatStyle(best.worst));
    m.td.title = `${sLabel(c.scenario)} · ${bLabel(c.backend)} · ${c.period_us} µs\n` +
      m.values.map((v) => `第 ${v.repeat} 轮：${v.lines.join('；')}${v.spike ? '（孤立尖峰）' : ''}`).join('\n');
  }

  // ---------- live chart, stats and system line
  function drawLive() {
    const p = { s: [cssVar('--s1'), cssVar('--s2')], grid: cssVar('--grid'), axis: cssVar('--axis'), ink2: cssVar('--ink-2'), surface: cssVar('--surface') };
    const gs = groupNames();
    fill($('live-legend'), gs.map((g, i) => h('span', {}, h('i', { style: `background:${p.s[i % 2]}` }), `${g} 核`)));
    const radius = live.secs.length < 3 ? 3 : 0;
    const datasets = gs.map((g, i) => ({ label: `${g} 核`, data: (live.series[g] || {})[live.mode] || [], borderColor: p.s[i % 2], backgroundColor: p.s[i % 2],
      borderWidth: 2, pointRadius: radius, pointHoverRadius: 4, tension: 0, spanGaps: true }));
    if (live.chart) {
      if (live.chart.data.datasets.length === datasets.length) {
        live.chart.data.labels = live.secs;
        live.chart.data.datasets.forEach((d, i) => { d.data = datasets[i].data; d.pointRadius = radius; });
        live.chart.update('none');
        return;
      }
      live.chart.destroy();
      live.chart = null;
    }
    if (!window.Chart) return;
    const tick = { color: p.ink2, font: { size: 11 } };
    live.chart = new Chart($('live-chart'), {
      type: 'line',
      data: { labels: live.secs, datasets },
      options: {
        responsive: true, maintainAspectRatio: false, animation: false, interaction: { mode: 'index', intersect: false },
        scales: {
          x: { type: 'linear', min: 0, max: Math.max(1, live.caseTotal), grid: { color: p.grid, drawTicks: false }, border: { color: p.axis }, ticks: tick,
            title: { display: true, text: '本工况第几秒', color: p.ink2, font: { size: 11 } } },
          y: { type: 'logarithmic', min: 1, grid: { color: p.grid, drawTicks: false }, border: { color: p.axis },
            ticks: Object.assign({}, tick, { callback: (v) => { const m = v / Math.pow(10, Math.floor(Math.log10(v) + 1e-9)); return [1, 2, 5].some((k) => Math.abs(m - k) < 1e-6) ? (v >= 1000 ? nf1.format(v / 1000) + ' ms' : nf0.format(v)) : ''; } }),
            title: { display: true, text: '每秒最大延迟 µs', color: p.ink2, font: { size: 11 } } },
        },
        plugins: { legend: { display: false }, tooltip: { backgroundColor: p.surface, titleColor: cssVar('--ink'), bodyColor: cssVar('--ink'), borderColor: cssVar('--border'), borderWidth: 1,
          callbacks: { title: (it) => `第 ${Math.floor(it[0].parsed.x)} 秒`, label: (it) => ` ${us(it.parsed.y)}  ${it.dataset.label}` } } },
      },
    });
  }
  function renderLiveStats() {
    const t = clear($('live-stats'));
    const k = live.mode;
    t.appendChild(h('thead', {}, h('tr', {}, ['核组', '最近一秒最大', '本工况最大', '样本', '深度睡眠唤醒', '错过周期'].map((x, i) => h('th', { class: i ? 'num' : '', text: x })))));
    const body = h('tbody');
    groupNames().forEach((g) => {
      const s = live.stats[g] || {};
      const iso = live.groups[g].filter((c) => (live.isolated || []).indexOf(c) >= 0);
      body.appendChild(h('tr', {}, h('td', { text: `${g}（CPU ${live.groups[g].join(',')}${iso.length ? `；隔离 ${iso.join(',')}` : ''}）` }),
        h('td', { class: 'num', text: us(s.last && s.last[k]) }), h('td', { class: 'num', text: us(s.max && s.max[k]) }),
        h('td', { class: 'num', text: s.samples ? nf0.format(s.samples) : '—' }), h('td', { class: 'num', text: s.samples ? nf0.format(s.deep || 0) : '—' }),
        h('td', { class: 'num', text: s.samples ? nf0.format(s.skipped || 0) : '—' })));
    });
    t.appendChild(body);
  }
  const UNITS = { cpu: ['计算', 'MiB/s'], memory: ['内存复制', 'MiB/s'], sched: ['线程交接', '次/s'], udp: ['UDP', '包/s'], disk: ['eMMC', '事务/s'] };
  function renderSys(tel, rates) {
    const box = clear($('live-sys'));
    const item = (label, value) => box.appendChild(h('span', {}, label + ' ', h('b', { text: value })));
    if (tel) {
      const temps = Object.keys(tel.temp_c || {}).map((k) => tel.temp_c[k]);
      if (temps.length) item('温度', nf1.format(Math.max.apply(null, temps)) + ' °C');
      if (tel.util && tel.util.length) item('CPU 利用率', nf0.format(tel.util.reduce((a, b) => a + b, 0) / tel.util.length) + '%');
      if (tel.deep_idle_pct && tel.deep_idle_pct.length) item('深度睡眠时间', nf0.format(tel.deep_idle_pct.reduce((a, b) => a + b, 0) / tel.deep_idle_pct.length) + '%');
      if (tel.ctxt_s != null) item('上下文切换', nf0.format(tel.ctxt_s) + '/s');
      if (tel.intr_s != null) item('中断', nf0.format(tel.intr_s) + '/s');
    }
    Object.keys(rates || {}).forEach((k) => item(UNITS[k] ? UNITS[k][0] : k, nf0.format(rates[k]) + ' ' + (UNITS[k] ? UNITS[k][1] : '/s')));
  }
  function updateProgress() {
    const frac = live.cases ? Math.min(1, (live.done + Math.min(1, live.caseSec / Math.max(1, live.caseTotal))) / live.cases) : 0;
    $('overall-bar').style.width = (frac * 100).toFixed(1) + '%';
    $('overall-text').textContent = live.cases ? `工况 ${Math.min(live.done + 1, live.cases)} / ${live.cases} · ${(frac * 100).toFixed(0)}%` : '准备中…';
    if (live.started && frac > 0.01) {
      const el = Date.now() / 1000 - live.started;
      $('eta').textContent = `已用 ${dur(el)} · 剩余约 ${dur(el / frac - el)}`;
    }
    $('case-bar').style.width = (Math.min(1, live.caseSec / Math.max(1, live.caseTotal)) * 100).toFixed(1) + '%';
  }

  // ---------- completed cases
  function doneHeader() {
    const gs = groupNames();
    const row1 = h('tr', {}, ['#', '工况', '测量路径', '周期 µs', '轮', '状态'].map((t, i) => h('th', { class: i === 0 || i === 3 || i === 4 ? 'num' : '', text: t, rowspan: '2' })),
      gs.map((g) => h('th', { colspan: '3', class: 'sep', style: 'text-align:center', text: `${g} 核` })),
      h('th', { class: 'num sep', rowspan: '2', text: '深度睡眠' }), h('th', { class: 'num', rowspan: '2', text: '错过周期' }));
    const row2 = h('tr', {}, gs.map((g) => [h('th', { class: 'num sep', text: 'P99.9 µs' }), h('th', { class: 'num', text: '最大 µs' }), h('th', { class: 'num', text: '×空载' })]));
    fill($('done-table').tHead, row1, row2);
  }
  function ratioCell(ref, v, isBase) {
    if (isBase) return h('td', { class: 'num muted', text: '基线' });
    if (ref == null || v == null) return h('td', { class: 'num muted', text: '—' });
    const r = v / ref;
    const level = (v - ref <= 3 || r < 1.25) ? 'none' : r < 2 ? 'mild' : r < 5 ? 'moderate' : 'severe';
    return h('td', { class: 'num' }, h('span', { class: 'ratio ' + level, title: { none: '无明显影响', mild: '轻度', moderate: '中度', severe: '严重' }[level] },
      h('span', { class: 'dot' }), '×' + nf1.format(r)));
  }
  function addDoneRow(c, ev) {
    const gs = groupNames();
    const st = { complete: ['good', '完成'], interrupted: ['warning', '中断'], failed: ['critical', '失败'] }[ev.status] || ['warning', ev.status];
    const groups = ev.groups || {};
    if (c.scenario === 'idle') gs.forEach((g) => { const x = groups[g]; if (x && x.samples) live.idleRef[`${c.backend}|${c.period_us}|${g}`] = x.nd_p999_us != null ? x.nd_p999_us : x.p999_us; });
    let samples = 0, deep = 0, skipped = 0;
    const cells = [];
    gs.forEach((g, gi) => {
      const x = groups[g] || {};
      samples += x.samples || 0; deep += x.deep || 0; skipped += x.skipped || 0;
      const p999 = x.samples ? (x.nd_p999_us != null ? x.nd_p999_us : x.p999_us) : null;
      const mx = x.samples ? x.max_nodeep_us : null;
      const spike = mx != null && p999 != null && mx > Math.max(5 * p999, p999 + 50);
      const maxTd = h('td', { class: 'num heat', title: spike ? '孤立尖峰：远高于该工况的 P99.9' : '' }, num(mx), spike ? h('span', { class: 'spike-mark', text: '▲' }) : null);
      if (mx != null) { maxTd.dataset.heat = mx; maxTd.setAttribute('style', heatStyle(mx)); }
      cells.push(h('td', { class: 'num' + (gi === 0 ? ' sep' : ' sep'), text: num(p999) }), maxTd,
        ratioCell(live.idleRef[`${c.backend}|${c.period_us}|${g}`], p999, c.scenario === 'idle'));
    });
    const tr = h('tr', {}, h('td', { class: 'num', text: String(ev.index) }), h('td', { text: sLabel(c.scenario) }), h('td', { text: bLabel(c.backend) }),
      h('td', { class: 'num', text: String(c.period_us || '') }), h('td', { class: 'num', text: String(c.repeat || '') }),
      h('td', { title: ev.error || '' }, h('span', { class: 'st ' + st[0] }, h('span', { class: 'dot' }), st[1])),
      cells, h('td', { class: 'num sep', text: samples ? (deep / samples * 100 < 0.1 && deep ? '<0.1%' : nf1.format(deep / samples * 100) + '%') : '—' }),
      h('td', { class: 'num', text: samples ? nf0.format(skipped) : '—' }));
    const tb = $('done-table').tBodies[0];
    tb.insertBefore(tr, tb.firstChild);
    $('done-count').textContent = `${tb.rows.length} 个`;
  }

  // ------------------------------------------------------------------ events
  function onEvent(ev) {
    const t = ev.type;
    if (t === 'job') {
      if (ev.host) $('run-host').textContent = `板子 ${ev.host}${ev.plan && ev.plan.label ? ' · ' + ev.plan.label : ''}`;
      if (ev.state === 'failed') { live.failed = true; $('run-title').textContent = '测试失败'; $('btn-stop').disabled = true; }
      if (ev.state === 'done' || ev.state === 'partial') { $('btn-stop').disabled = true; $('run-title').textContent = ev.state === 'done' ? '测试完成' : '测试已停止'; }
      if (ev.state === 'partial') live.partial = true;
    } else if (t === 'stage') {
      lastStage = ev.stage === 'failed' ? lastStage : ev.stage;
      renderStepper(lastStage, ev.stage === 'failed');
      if (ev.stage === 'failed') { $('run-title').textContent = '测试失败'; $('overall-text').textContent = ev.detail || '失败'; }
      else if (ev.stage === 'downloading') $('run-title').textContent = '正在取回结果';
      else if (ev.stage === 'analyzing') $('run-title').textContent = '正在分析';
    } else if (t === 'log') {
      log(ev.msg, ev.level === 'error' ? 'error' : ev.level === 'warn' ? 'warn' : '', ev.ts);
    } else if (t === 'connection') {
      const ind = $('conn-indicator');
      ind.hidden = false;
      ind.className = 'badge ' + (ev.state === 'ok' ? 'good' : 'critical');
      ind.lastChild.textContent = ev.state === 'ok' ? '连接正常' : '连接中断，正在重连…';
    } else if (t === 'board_start') {
      live.cases = ev.cases;
      live.started = ev.ts;
      live.plan = ev.plan;
      live.groups = {};
      live.isolated = ev.env.isolated_cpus || [];
      (ev.env.cpus || []).forEach((c) => { if ((ev.plan.cpus || []).indexOf(c.cpu) >= 0) (live.groups[c.group] = live.groups[c.group] || []).push(c.cpu); });
      buildMatrix(ev.plan);
      doneHeader();
      renderLiveStats();
      updateProgress();
    } else if (t === 'board_case_start') {
      live.current = ev;
      live.cells[ev.index] = ev;
      live.caseTotal = ev.seconds;
      live.caseSec = 0;
      live.secs = [];
      live.series = {};
      live.stats = {};
      live.lastLoad = null;
      $('cur-desc').textContent = `${sLabel(ev.scenario)} · ${bLabel(ev.backend)} · 周期 ${ev.period_us} µs · 第 ${ev.repeat} 轮 · 工况 ${ev.index}/${ev.total}`;
      $('case-text').textContent = `0 / ${ev.seconds} 秒`;
      if (live.chart) { live.chart.destroy(); live.chart = null; }
      matrixRunning(ev);
      drawLive();
      renderLiveStats();
      renderSys(null, null);
      updateProgress();
    } else if (t === 'board_tick') {
      live.caseSec = ev.sec + 1;
      live.secs.push(ev.sec + 0.5);
      groupNames().forEach((g) => {
        const idx = [];
        ev.cpus.forEach((c, i) => { if (live.groups[g].indexOf(c) >= 0) idx.push(i); });
        const s = (live.series[g] = live.series[g] || { nd: [], all: [] });
        const mx = Math.max.apply(null, idx.map((i) => ev.max_us[i] || 0));
        const nd = Math.max.apply(null, idx.map((i) => ev.max_nodeep_us[i] || 0));
        s.all.push(mx > 0 ? mx : null);
        s.nd.push(nd > 0 ? nd : null);
        const st = (live.stats[g] = live.stats[g] || { last: {}, max: {}, samples: 0, deep: 0, skipped: 0 });
        st.last = { nd: nd || null, all: mx || null };
        st.max = { nd: Math.max(st.max.nd || 0, nd) || null, all: Math.max(st.max.all || 0, mx) || null };
        idx.forEach((i) => { st.samples += ev.samples[i] || 0; st.deep += ev.deep[i] || 0; st.skipped += ev.skipped[i] || 0; });
      });
      let rates = null;
      if (ev.load) {
        if (live.lastLoad && ev.ts > live.lastTs) {
          rates = {};
          Object.keys(ev.load).forEach((k) => { rates[k] = Math.max(0, (ev.load[k] - (live.lastLoad[k] || 0)) / (ev.ts - live.lastTs)); });
        }
        live.lastLoad = ev.load;
        live.lastTs = ev.ts;
      }
      $('case-text').textContent = `${Math.min(live.caseSec, live.caseTotal)} / ${live.caseTotal} 秒`;
      drawLive();
      renderLiveStats();
      renderSys(ev.telemetry, rates);
      updateProgress();
    } else if (t === 'board_case_end') {
      live.done = ev.index;
      live.caseSec = 0;
      const c = live.cells[ev.index] || live.current || {};
      matrixDone(c, ev);
      addDoneRow(c, ev);
      if (ev.error) log(`工况 ${ev.index}：${ev.error}`, ev.status === 'failed' ? 'error' : 'warn', ev.ts);
      updateProgress();
    } else if (t === 'board_link') {
      // Hardware ports only: which are down now, shown until they come back.
      if (!ev.physical) return;
      live.linksDown = live.linksDown || {};
      if (ev.state === 'up') delete live.linksDown[ev.ifname];
      else live.linksDown[ev.ifname] = ev.control;
      const names = Object.keys(live.linksDown);
      const ind = $('link-indicator');
      ind.hidden = !names.length;
      ind.lastChild.textContent = `网口 ${names.join('、')} 断开`;
      ind.title = '断开期间的工况结果可能偏乐观，报告中会标出' +
        (names.some((n) => live.linksDown[n]) ? '。电脑经此网口连接板子，板上测试继续运行' : '');
    } else if (t === 'board_log') {
      log('板上：' + ev.msg, ev.level === 'warn' ? 'warn' : ev.level === 'error' ? 'error' : '', ev.ts);
    } else if (t === 'board_done') {
      live.done = live.cases;
      Object.keys(live.mx).forEach((k) => live.mx[k].td.classList.remove('run'));
      updateProgress();
    } else if (t === 'report') {
      live.report = ev;
      showResult(ev);
    }
  }

  let source = null;
  function listen(since) {
    if (source) source.close();
    source = new EventSource(`/api/events?since=${since}&token=${encodeURIComponent(TOKEN)}`);
    source.onmessage = (m) => { try { onEvent(JSON.parse(m.data)); } catch (e) { if (window.console) console.error(e); } };
    source.addEventListener('reset', () => { source.close(); init(); });
  }

  function showResult(ev) {
    const url = ev.url, id = ev.run;
    $('res-open').href = url;
    $('res-html').href = url;
    $('res-html').setAttribute('download', `rk1-rtbench-${id}.html`);
    $('res-csv').href = `/reports/${id}/summary.csv`;
    $('res-zip').href = `/reports/${id}/raw.zip`;
    const k = (ev.kpis || []).map((x) => `${x.label || x.group + ' 核'} ${us(x.worst_nd_max)}`).join('，');
    $('res-badge').className = 'badge ' + (live.failed ? 'critical' : live.partial ? 'warning' : 'good');
    $('res-eyebrow').textContent = live.failed ? '未完成' : live.partial ? '部分完成' : '测试完成';
    $('res-title').textContent = live.partial ? '测试已停止，已生成部分报告' : '报告已生成';
    $('res-sub').textContent = `测试 ${id}${k ? ' · 实时线程各压力下最坏延迟（不含深度睡眠唤醒）：' + k : ''}`;
    $('report-frame').src = url;
    show('result');
  }

  async function history() {
    const st = await api('/api/state');
    $('hist-dir').textContent = `数据目录：${st.data_dir}`;
    const table = $('hist-table');
    fill(table.tHead, h('tr', {}, ['测试', '标签', '板子', '状态', '工况', '最坏延迟（实时线程，不含深度睡眠）', ''].map((t, i) => h('th', { class: i === 4 ? 'num' : '', text: t }))));
    fill(table.tBodies[0], st.reports.length ? st.reports.map((r) => h('tr', {},
      h('td', { text: r.id }), h('td', { text: r.label || '' }), h('td', { text: r.host || '' }),
      h('td', {}, r.status ? h('span', { class: 'st ' + (r.status === 'finished' ? 'good' : 'warning') }, h('span', { class: 'dot' }), r.status === 'finished' ? '完成' : '部分') : h('span', { class: 'muted', text: '无报告' })),
      h('td', { class: 'num', text: r.cases ? String(r.cases) : '—' }),
      h('td', { text: (r.kpis || []).map((x) => `${x.label || x.group} ${us(x.worst_nd_max)}`).join('，') || '—' }),
      h('td', {}, r.report ? h('a', { href: `/reports/${r.id}/report.html`, target: '_blank', rel: 'noopener', text: '打开报告' }) : null)))
      : h('tr', {}, h('td', { colspan: '7', class: 'muted', text: '还没有测试记录。' })));
    show('history');
  }

  async function init() {
    let theme = 'auto';
    try { theme = localStorage.getItem('rtb-theme') || 'auto'; } catch (e) { theme = 'auto'; }
    resetRun();
    applyTheme(theme);
    $('theme').value = theme;
    let st = null;
    try { st = await api('/api/state'); } catch (e) { st = null; }
    if (st && st.job) {
      show('run');
      listen(0);
      if (st.job.state !== 'running' && st.job.report) {
        // A finished job: show its result from the server state; the replayed stream fills the run view behind it.
        live.partial = st.job.state === 'partial';
        const r = (st.reports || []).find((x) => x.id === st.job.id);
        showResult({ url: st.job.report, run: st.job.id, kpis: r ? r.kpis : [] });
      }
    } else {
      show('setup');
    }
  }

  // ------------------------------------------------------------------ wiring
  Array.prototype.forEach.call(document.querySelectorAll('#presets button'), (b) => b.addEventListener('click', () => applyPreset(b.dataset.preset)));
  $('auth-seg').addEventListener('click', (e) => { const b = e.target.closest('button'); if (b) { setAuth(b.dataset.auth); savePrefs(); } });
  ['seconds', 'repeats', 'budget', 'probe-warmup', 'cpus', 'load-cpus', 'warmup', 'priority', 'soft-priority', 'memory', 'label', 'host', 'port', 'user', 'key']
    .forEach((id) => $(id).addEventListener('input', () => { if (id === 'seconds' || id === 'repeats') markCustom(); estimate(); }));
  $('btn-probe').addEventListener('click', probe);
  $('btn-start').addEventListener('click', start);
  $('btn-stop').addEventListener('click', async () => {
    if (!window.confirm('停止测试？板上会结束当前工况并保存已完成的数据，然后生成部分报告。')) return;
    $('btn-stop').disabled = true;
    try { await api('/api/stop', {}); } catch (e) { log(e.message, 'error'); $('btn-stop').disabled = false; }
  });
  $('btn-new').addEventListener('click', () => show('setup'));
  $('btn-home').addEventListener('click', async () => {
    const st = await api('/api/state').catch(() => null);
    show(st && st.job && st.job.state === 'running' ? 'run' : 'setup');
  });
  $('btn-run-view').addEventListener('click', () => show('run'));
  $('btn-history').addEventListener('click', () => history().catch((e) => window.alert(e.message)));
  $('btn-hist-close').addEventListener('click', async () => {
    const st = await api('/api/state').catch(() => null);
    show(st && st.job && st.job.state === 'running' ? 'run' : live.report ? 'result' : 'setup');
  });
  $('theme').addEventListener('change', (e) => applyTheme(e.target.value));
  $('live-deep').addEventListener('click', (e) => {
    const b = e.target.closest('button');
    if (!b) return;
    live.mode = b.dataset.v;
    Array.prototype.forEach.call($('live-deep').querySelectorAll('button'), (x) => x.setAttribute('aria-pressed', String(x === b)));
    drawLive();
    renderLiveStats();
  });
  if (window.matchMedia) {
    const mq = window.matchMedia('(prefers-color-scheme: dark)');
    const fn = () => { if (!document.documentElement.getAttribute('data-theme')) applyTheme('auto'); };
    if (mq.addEventListener) mq.addEventListener('change', fn); else if (mq.addListener) mq.addListener(fn);
  }
  loadPrefs();
  init();
})();
