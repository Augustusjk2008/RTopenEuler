/* RK1 real-time bench report renderer (vanilla JS + Chart.js 4). Reads the JSON in #rtb-data. */
(function () {
  'use strict';
  const D = JSON.parse(document.getElementById('rtb-data').textContent);
  const L = D.labels;
  const dims = D.dims;
  const root = document.getElementById('report');
  const charts = [];

  // ------------------------------------------------------------------ DOM helpers (text only; data is untrusted)
  function h(tag, attrs, ...kids) {
    const el = document.createElement(tag);
    for (const [k, v] of Object.entries(attrs || {})) {
      if (v == null || v === false) continue;
      if (k === 'class') el.className = v;
      else if (k === 'text') el.textContent = v;
      else if (k === 'style') el.setAttribute('style', v);
      else if (k.startsWith('on')) el.addEventListener(k.slice(2), v);
      else el.setAttribute(k, v === true ? '' : v);
    }
    for (const kid of kids.flat()) {
      if (kid == null || kid === false) continue;
      el.append(kid instanceof Node ? kid : document.createTextNode(String(kid)));
    }
    return el;
  }
  function clear(el) { while (el.firstChild) el.removeChild(el.firstChild); return el; }
  function onSchemeChange(fn) {
    if (!window.matchMedia) return;
    const mq = window.matchMedia('(prefers-color-scheme: dark)');
    if (mq.addEventListener) mq.addEventListener('change', fn); else if (mq.addListener) mq.addListener(fn);
  }

  // ------------------------------------------------------------------ formatting
  const nf0 = new Intl.NumberFormat('zh-CN', { maximumFractionDigits: 0 });
  const nf1 = new Intl.NumberFormat('zh-CN', { maximumFractionDigits: 1 });
  function num(v) {
    if (v == null || Number.isNaN(v)) return '—';
    return v >= 100 ? nf0.format(v) : nf1.format(v);
  }
  function us(v) {
    if (v == null || Number.isNaN(v)) return '—';
    if (v >= 1000) return nf1.format(v / 1000) + ' ms';
    return num(v) + ' µs';
  }
  function pct(v, digits) {
    if (v == null) return '—';
    const p = v * 100;
    if (p > 0 && p < 0.1) return '<0.1%';
    return p.toFixed(digits == null ? 1 : digits).replace(/\.0$/, '') + '%';
  }
  function count(v) { return v == null ? '—' : nf0.format(v); }
  const UNITS = { MiB: 'MiB', 'round trips': '次往返', packets: '个报文', transactions: '次事务' };
  const unitLabel = (u) => UNITS[u] || u;
  const sLabel = (s) => L.scenarios[s] || s;
  const bLabel = (b) => L.backends[b] || b;
  const gLabel = (g) => (L.groups && L.groups[g]) || (g === 'all' ? '全部核' : `${g} 核`);
  const gShort = (g) => ({ all: '全部', isolated: '隔离核', housekeeping: '非隔离核' })[g] || g;
  // Groups: core types, "all" (several types), and the isolated / other CPUs when isolcpus= is set.
  const kindOf = (g) => (dims.group_kind || {})[g] || (g === 'all' ? 'all' : 'type');
  const typeGroups = dims.groups.filter((g) => kindOf(g) === 'type');
  const isoGroups = dims.groups.filter((g) => kindOf(g) === 'isolation');
  const allGroup = dims.all_group || (dims.groups.indexOf('all') >= 0 ? 'all' : dims.groups[0]);
  function tthread() {   // per-CPU thread that runs the timer softirqs on the tested kernel
    return ((D.meta && D.meta.env) || {}).timer_thread || 'ksoftirqd';
  }

  function cpuList(cpus) {   // [0,1,2,3,5] -> "0-3,5"
    const s = Array.from(new Set(cpus || [])).sort((a, b) => a - b), out = [];
    for (let i = 0; i < s.length;) {
      let j = i;
      while (j + 1 < s.length && s[j + 1] === s[j] + 1) j++;
      out.push(j - i >= 2 ? `${s[i]}-${s[j]}` : s.slice(i, j + 1).join(','));
      i = j + 1;
    }
    return out.join(',');
  }
  function gCpus(g) { return (dims.group_cpus[g] || []).join(', '); }

  // ------------------------------------------------------------------ theme & colors
  function cssVar(name) { return getComputedStyle(document.documentElement).getPropertyValue(name).trim(); }
  function isDark() {
    const t = document.documentElement.getAttribute('data-theme');
    if (t) return t === 'dark';
    return window.matchMedia && window.matchMedia('(prefers-color-scheme: dark)').matches;
  }
  function pal() {
    return {
      s: [cssVar('--s1'), cssVar('--s2'), cssVar('--s3'), cssVar('--s4')],
      base: cssVar('--base'), grid: cssVar('--grid'), axis: cssVar('--axis'), ink: cssVar('--ink'), ink2: cssVar('--ink-2'),
      surface: cssVar('--surface'), ord: [cssVar('--ord-1'), cssVar('--ord-2'), cssVar('--ord-3')],
      critical: cssVar('--critical'),
    };
  }
  const HEAT = ['#cce3fd', '#b6d5f8', '#9dc8f7', '#84b9f3', '#6aabf1', '#519ced', '#338ced', '#257de0', '#2370cd', '#1b64be', '#1757ac', '#0f4a96', '#0e3d7e'];
  function heatStyle(v, lo, hi) {
    if (v == null || lo == null || hi == null) return '';
    const a = Math.log(Math.max(lo, 0.5)), b = Math.log(Math.max(hi, lo * 1.0001, 0.6));
    let t = b > a ? (Math.log(Math.max(v, 0.5)) - a) / (b - a) : 0;
    t = Math.min(1, Math.max(0, t));
    const ramp = isDark() ? HEAT.slice().reverse() : HEAT;
    const i = Math.round(t * (ramp.length - 1));
    const fill = ramp[i];
    const r = parseInt(fill.slice(1, 3), 16), g = parseInt(fill.slice(3, 5), 16), bl = parseInt(fill.slice(5, 7), 16);
    const lum = (0.2126 * r + 0.7152 * g + 0.0722 * bl) / 255;
    return `background:${fill};color:${lum > 0.55 ? '#0b0b0b' : '#ffffff'}`;
  }
  const IMPACT = { none: 'good', mild: 'warning', moderate: 'serious', severe: 'critical', 'n/a': 'neutral' };
  function badge(level, text) {
    return h('span', { class: 'badge ' + (IMPACT[level] || level || 'neutral') }, h('span', { class: 'dot', 'aria-hidden': 'true' }), text);
  }

  // ------------------------------------------------------------------ Chart.js setup
  const crosshair = {
    id: 'crosshair',
    afterDraw(chart) {
      const act = chart.tooltip && chart.tooltip.getActiveElements && chart.tooltip.getActiveElements();
      if (!act || !act.length || chart.config.type !== 'line') return;
      const x = act[0].element.x, ya = chart.scales.y;
      const ctx = chart.ctx;
      ctx.save();
      ctx.strokeStyle = pal().axis;
      ctx.lineWidth = 1;
      ctx.beginPath();
      ctx.moveTo(x, ya.top);
      ctx.lineTo(x, ya.bottom);
      ctx.stroke();
      ctx.restore();
    },
  };
  const budgetLine = {
    id: 'budgetLine',
    afterDatasetsDraw(chart, args, opts) {
      if (!opts || !opts.value) return;
      const sc = chart.scales[opts.axis || 'x'];
      if (!sc) return;
      const v = sc.getPixelForValue(opts.value);
      const ctx = chart.ctx;
      ctx.save();
      ctx.strokeStyle = pal().critical;
      ctx.lineWidth = 1;
      ctx.beginPath();
      if ((opts.axis || 'x') === 'x') {
        if (v < sc.left || v > sc.right) { ctx.restore(); return; }
        ctx.moveTo(v, chart.chartArea.top); ctx.lineTo(v, chart.chartArea.bottom);
      } else {
        if (v < sc.top || v > sc.bottom) { ctx.restore(); return; }
        ctx.moveTo(chart.chartArea.left, v); ctx.lineTo(chart.chartArea.right, v);
      }
      ctx.stroke();
      ctx.fillStyle = pal().ink2;
      ctx.font = '11px ' + cssVar('--font');
      ctx.fillText('门限 ' + opts.value + ' µs', (opts.axis || 'x') === 'x' ? v + 4 : chart.chartArea.left + 4, (opts.axis || 'x') === 'x' ? chart.chartArea.top + 10 : v - 4);
      ctx.restore();
    },
  };
  if (window.Chart) Chart.register(crosshair, budgetLine);

  function externalTooltip(fmtTitle, fmtValue) {
    return function (context) {
      const { chart, tooltip } = context;
      let el = chart.canvas.parentNode.querySelector('.tooltip-rt');
      if (!el) {
        el = h('div', { class: 'tooltip-rt', role: 'status' });
        chart.canvas.parentNode.append(el);
      }
      if (tooltip.opacity === 0) { el.style.opacity = 0; return; }
      clear(el);
      const pts = tooltip.dataPoints || [];
      if (pts.length) el.append(h('div', { class: 't', text: fmtTitle(pts[0]) }));
      const sorted = pts.slice().sort((a, b) => (b.parsed[chart.options.indexAxis === 'y' ? 'x' : 'y'] ?? -1) - (a.parsed[chart.options.indexAxis === 'y' ? 'x' : 'y'] ?? -1));
      for (const p of sorted) {
        const v = p.parsed[chart.options.indexAxis === 'y' ? 'x' : 'y'];
        if (v == null) continue;
        const color = p.dataset.borderColor && typeof p.dataset.borderColor === 'string' ? p.dataset.borderColor : p.dataset.backgroundColor;
        el.append(h('div', { class: 'r' }, h('i', { style: `background:${color}` }), h('b', { text: fmtValue(v, p) }), h('span', { text: p.dataset.label })));
      }
      el.style.opacity = 1;
      const w = el.offsetWidth, cw = chart.canvas.parentNode.clientWidth;
      let left = tooltip.caretX + 14;
      if (left + w > cw) left = tooltip.caretX - w - 14;
      el.style.left = Math.max(0, left) + 'px';
      el.style.top = Math.max(0, tooltip.caretY - 20) + 'px';
    };
  }

  function baseOptions(p, extra) {
    const o = Object.assign({
      responsive: true, maintainAspectRatio: false, animation: false, normalized: true,
      interaction: { mode: 'index', intersect: false },
    }, extra || {});
    o.plugins = Object.assign({}, (extra && extra.plugins) || {}, { legend: { display: false } });
    if (!o.plugins.tooltip) o.plugins.tooltip = { enabled: false };
    return o;
  }
  function axis(p, o) {
    return Object.assign({
      grid: { color: p.grid, drawTicks: false, lineWidth: 1 },
      border: { color: p.axis, width: 1 },
      ticks: { color: p.ink2, font: { size: 11.5 }, padding: 6 },
      title: { display: !!(o && o.title), text: o && o.title, color: p.ink2, font: { size: 12 } },
    }, o || {});
  }
  const SUP = { '-': '⁻', 0: '⁰', 1: '¹', 2: '²', 3: '³', 4: '⁴', 5: '⁵', 6: '⁶', 7: '⁷', 8: '⁸', 9: '⁹' };
  function probTick(v) {
    const e = Math.round(Math.log10(v));
    if (Math.abs(Math.log10(v) - e) > 1e-6) return '';
    if (e >= -2) return pct(v, 0);
    return '10' + String(e).split('').map((c) => SUP[c]).join('');
  }
  function logUsTick(v) {
    const mant = v / Math.pow(10, Math.floor(Math.log10(v) + 1e-9));
    if (![1, 2, 5].some((k) => Math.abs(mant - k) < 1e-6)) return '';
    return v >= 1000 ? nf1.format(v / 1000) + ' ms' : nf0.format(v);
  }
  function compactTick(v) {    // 812000 -> 812k: keeps narrow axes readable
    const a = Math.abs(v);
    if (a >= 1e6) return nf1.format(v / 1e6) + 'M';
    if (a >= 1e4) return nf0.format(v / 1e3) + 'k';
    return nf0.format(v);
  }
  function logUsTick10(v) {   // decades only, for narrow charts
    const e = Math.log10(v);
    if (Math.abs(e - Math.round(e)) > 1e-6) return '';
    return v >= 1000 ? nf1.format(v / 1000) + ' ms' : nf0.format(v);
  }
  function makeChart(canvas, cfg) {
    const c = new Chart(canvas, cfg);
    charts.push(c);
    return c;
  }
  function legend(items) {
    return h('div', { class: 'legend' }, items.map((it) => h('span', {},
      h('i', { class: it.box ? 'box' : '', style: `background:${it.color}` }), it.label)));
  }
  // A chart card body with a table-view twin (accessibility relief and print).
  function chartBlock(heightClass, legendItems, tableFn) {
    const wrap = h('div', { class: 'chart-block' });
    const canvasWrap = h('div', { class: 'chart ' + heightClass });
    const canvas = h('canvas', { role: 'img' });
    canvasWrap.append(canvas);
    if (legendItems) wrap.append(legend(legendItems));
    wrap.append(canvasWrap);
    const tv = h('div', { class: 'tableview table-wrap' });
    wrap.append(tv);
    wrap.toggle = () => {
      if (!tv.childNodes.length && tableFn) tv.append(tableFn());
      wrap.classList.toggle('show-table');
    };
    return { wrap, canvas };
  }
  function tableToggle(block) {
    return h('button', { class: 'btn', type: 'button', onclick: (e) => {
      block.toggle();
      e.currentTarget.textContent = block.classList.contains('show-table') ? '图表' : '表格';
    } }, '表格');
  }
  function simpleTable(head, rows, numericFrom) {
    return h('table', { class: 'data' },
      h('thead', {}, h('tr', {}, head.map((t, i) => h('th', { class: i >= (numericFrom ?? 1) ? 'num' : '', text: t })))),
      h('tbody', {}, rows.map((r) => h('tr', {}, r.map((v, i) => h('td', { class: i >= (numericFrom ?? 1) ? 'num' : '', text: v }))))));
  }

  // ------------------------------------------------------------------ state
  const S = {
    backend: dims.backends.includes('rt') ? 'rt' : dims.backends[0],
    period: dims.periods[0],
    group: isoGroups[0] || typeGroups[0] || dims.groups[0],
    deep: 'exclude',
    metric: 'p999',
    tlCase: null,
    outScen: null,
  };
  const stress = dims.scenarios.filter((s) => s !== 'idle' && s !== 'idle-nodeep');
  function cell(be, per, g, sc) { return D.cells[`${be}|${per}|${g}|${sc}`]; }
  function cur(sc) { return cell(S.backend, S.period, S.group, sc); }
  const ND = { p50: 'nd_p50', p90: 'nd_p90', p99: 'nd_p99', p999: 'nd_p999', p9999: 'nd_p9999', max: 'nd_max', mean: 'nd_mean', samples: 'nd_samples' };
  function m(c, key) { if (!c) return null; return S.deep === 'exclude' ? c[ND[key] || key] : c[key]; }
  const METRICS = { p99: 'P99', p999: 'P99.9', p9999: 'P99.99', max: '最大值' };

  // ------------------------------------------------------------------ static parts
  function header() {
    const meta = D.meta, env = meta.env || {};
    const status = meta.status === 'finished' ? ['good', '全部完成'] : ['warning', '部分完成'];
    const theme = h('select', { 'aria-label': '配色', onchange: (e) => {
      if (e.target.value === 'auto') document.documentElement.removeAttribute('data-theme');
      else document.documentElement.setAttribute('data-theme', e.target.value);
      rerender();
    } }, h('option', { value: 'auto', text: '跟随系统' }), h('option', { value: 'light', text: '浅色' }), h('option', { value: 'dark', text: '深色' }));
    const started = (meta.plan && meta.plan.run_id) || meta.run_id;
    return h('header', { class: 'rep-head' },
      h('div', {},
        h('div', { class: 'eyebrow', text: 'RK1 实时性测试报告' }),
        h('h1', { text: meta.label && meta.label !== meta.run_id ? meta.label : `测试 ${meta.run_id}` }),
        h('div', { class: 'sub' },
          badge(status[0], status[1]),
          h('span', { text: env.model || '未知板型' }),
          h('span', { text: `内核 ${env.kernel_release || ''}` }),
          h('span', { text: `批次 ${started}` }),
          meta.finished_local ? h('span', { text: `生成于 ${meta.finished_local}` }) : null)),
      h('div', { class: 'actions' }, theme, h('button', { class: 'btn', type: 'button', onclick: () => window.print() }, '打印 / PDF')));
  }

  function kpis() {
    const wrap = h('section', { class: 'kpis', 'aria-label': '关键指标' });
    const be = dims.backends.includes('rt') ? 'rt' : dims.backends[0];
    const per = dims.periods[0];
    const groups = isoGroups.concat(typeGroups);
    let first = true;
    for (const g of groups.length ? groups : dims.groups) {
      let worst = null;
      for (const sc of (stress.length ? stress : dims.scenarios)) {
        const c = cell(be, per, g, sc);
        if (c && c.nd_max != null && (!worst || c.nd_max > worst.v)) worst = { v: c.nd_max, sc };
      }
      const base = cell(be, per, g, 'idle');
      const tile = h('div', { class: 'kpi' + (first ? ' hero' : '') },
        h('div', { class: 'label', text: `${bLabel(be)} · ${gLabel(g)} · 各压力最坏延迟` }),
        h('div', { class: 'value' }, worst ? num(worst.v) : '—', h('small', { text: worst && worst.v >= 1000 ? '' : 'µs' })),
        h('div', { class: 'foot', text: worst ? `出现在 ${sLabel(worst.sc)}；空载 P99.9 ${us(base && base.nd_p999)}（不含深度睡眠唤醒）` : '没有压力工况数据' }));
      if (worst && worst.v >= 1000) tile.querySelector('.value').firstChild.textContent = nf1.format(worst.v / 1000) + ' ms';
      wrap.append(tile);
      first = false;
    }
    let deepShare = null, missed = 0, samples = 0;
    for (const [k, c] of Object.entries(D.cells)) {
      const [, , g, sc] = k.split('|');
      if (g === allGroup) { missed += c.skipped; samples += c.samples; }
      if (sc === 'idle' && k.startsWith(`${be}|${per}|`) && g === allGroup) deepShare = c.deep_share;
    }
    wrap.append(h('div', { class: 'kpi' }, h('div', { class: 'label', text: '空载时从深度睡眠唤醒的样本' }),
      h('div', { class: 'value', text: deepShare == null ? '—' : pct(deepShare) }),
      h('div', { class: 'foot', text: '这些样本单独统计，见“深度睡眠”一节' })));
    wrap.append(h('div', { class: 'kpi' }, h('div', { class: 'label', text: '错过的计划周期' }),
      h('div', { class: 'value', text: count(missed) }),
      h('div', { class: 'foot', text: `共 ${count(samples)} 个样本，${D.cases.length} 个工况` })));
    if (D.meta.budget_us) {
      const over = Object.entries(D.cells).filter(([k]) => k.split('|')[2] === allGroup).reduce((a, [, c]) => a + c.over_budget, 0);
      wrap.append(h('div', { class: 'kpi' }, h('div', { class: 'label', text: `超过门限 ${D.meta.budget_us} µs 的样本` }),
        h('div', { class: 'value', text: count(over) }), h('div', { class: 'foot' }, over ? badge('critical', '有超限') : badge('good', '全部满足'))));
    }
    return wrap;
  }

  function findingsCard() {
    const icon = { good: '✓', info: 'i', warn: '!', bad: '✕' };
    const lvl = { good: '良好', info: '说明', warn: '注意', bad: '问题' };
    return h('section', { class: 'card', 'aria-labelledby': 'h-find' },
      h('header', {}, h('div', {}, h('h2', { id: 'h-find', text: '结论' }),
        h('p', { text: '由测量数据自动归纳。延迟均指定时器计划时刻到代码实际开始执行的时间（到期延迟）。' }))),
      D.findings.length ? h('ul', { class: 'findings' }, D.findings.map((f) => h('li', { class: f.level },
        h('span', { class: 'icon', 'aria-hidden': 'true', text: icon[f.level] || 'i' }),
        h('div', {}, h('h4', {}, f.title, h('span', { class: 'lvl', text: lvl[f.level] || '' })), h('p', { text: f.text })))))
        : h('p', { class: 'empty', text: '没有可归纳的结论（数据不足）。' }));
  }

  function filters() {
    const bar = h('nav', { class: 'filters', 'aria-label': '筛选' });
    function seg(label, options, key) {
      const group = h('div', { class: 'seg', role: 'group', 'aria-label': label });
      for (const [val, text] of options) {
        group.append(h('button', { type: 'button', 'aria-pressed': String(S[key] === val), onclick: () => { S[key] = val; rerender(); } }, text));
      }
      return h('label', {}, label, group);
    }
    bar.append(seg('测量路径', dims.backends.map((b) => [b, bLabel(b)]), 'backend'));
    if (dims.periods.length > 1) bar.append(seg('周期', dims.periods.map((p) => [p, `${p} µs`]), 'period'));
    bar.append(seg('CPU', dims.groups.map((g) => [g, gShort(g)]), 'group'));
    bar.append(seg('深度睡眠唤醒', [['exclude', '不计入'], ['include', '计入']], 'deep'));
    const sel = h('select', { 'aria-label': '热图指标', onchange: (e) => { S.metric = e.target.value; rerender(); } },
      Object.entries(METRICS).map(([k, t]) => h('option', { value: k, selected: S.metric === k ? true : null, text: t })));
    bar.append(h('label', {}, '热图指标', sel));
    return bar;
  }

  // ------------------------------------------------------------------ sections
  function overviewCard() {
    const rows = dims.scenarios.map((sc) => ({ sc, c: cur(sc) })).filter((r) => r.c);
    const card = h('section', { class: 'card', 'aria-labelledby': 'h-ov' },
      h('header', {}, h('div', {}, h('h2', { id: 'h-ov', text: '各工况延迟总览' }),
        h('p', { text: `${bLabel(S.backend)}，周期 ${S.period} µs，${gLabel(S.group)}（CPU ${gCpus(S.group)}）。` +
          (S.deep === 'exclude' ? '不含深度睡眠唤醒的样本。' : '含深度睡眠唤醒的样本。') + '颜色越深延迟越高（对数刻度）；最后一列以空载为基线。' }))));
    if (!rows.length) { card.append(h('p', { class: 'empty', text: '该组合没有数据。' })); return card; }
    const keys = ['p50', 'p90', 'p99', 'p999', 'p9999', 'max'];
    const vals = rows.flatMap((r) => keys.map((k) => m(r.c, k))).filter((v) => v != null && v > 0);
    const lo = Math.min(...vals), hi = Math.max(...vals);
    const base = cur('idle');
    const head = ['工况', '样本', 'P50', 'P90', 'P99', 'P99.9', 'P99.99', '最大值', '错过周期', '深度睡眠唤醒', '预热期最大', '相对空载 P99.9'];
    const tbody = h('tbody');
    for (const { sc, c } of rows) {
      const tr = h('tr', { class: sc === 'idle' ? 'base' : '' });
      tr.append(h('td', { class: 'rowlabel' }, sLabel(sc), h('small', { text: L.scenario_desc[sc] || '' })));
      tr.append(h('td', { class: 'num', text: count(m(c, 'samples')) }));
      for (const k of keys) {
        const v = m(c, k);
        const sp = k === 'max' && S.deep === 'exclude' && c.spike ? c.spike : null;
        const when = sp ? (sp.exact_time === false ? `第 ${Math.floor(sp.t)}–${Math.floor(sp.t) + 1} 秒之间` : `第 ${nf1.format(sp.t)} 秒`) : '';
        const title = sp ? `孤立尖峰：${when}，CPU ${sp.cpu}，第 ${sp.repeat} 轮；其余样本最大 ${us(sp.next)}`
          : `${sLabel(sc)} ${head[keys.indexOf(k) + 2]} = ${us(v)}`;
        tr.append(h('td', { class: 'num heat', style: heatStyle(v, lo, hi), title }, num(v), sp ? h('span', { class: 'spike-mark', text: '▲' }) : null));
      }
      tr.append(h('td', { class: 'num', text: count(c.skipped) }));
      tr.append(h('td', { class: 'num', text: pct(c.deep_share) }));
      tr.append(h('td', { class: 'num muted', text: num(S.deep === 'exclude' ? (c.warmup_max_nd ?? c.warmup_max) : c.warmup_max) }));
      const imp = (D.impact[`${S.backend}|${S.period}|${S.group}`] || []).find((r) => r.scenario === sc);
      let rel = h('span', { class: 'muted', text: sc === 'idle' ? '基线' : '—' });
      if (imp && imp.level !== 'n/a') {
        const b = m(base, 'p999'), v = m(c, 'p999');
        const ratio = b && v ? v / b : null;
        rel = h('span', {}, badge(imp.level, `${L.impact[imp.level]}${ratio ? ' ×' + nf1.format(ratio) : ''}`));
      }
      tr.append(h('td', { class: 'num' }, rel));
      tbody.append(tr);
    }
    card.append(h('div', { class: 'table-wrap' }, h('table', { class: 'data' },
      h('thead', {}, h('tr', {}, head.map((t, i) => h('th', { class: i ? 'num' : '', text: (i >= 2 && i <= 7) || i === 10 ? t + ' µs' : t })))), tbody)));
    const wm = (D.meta.plan && D.meta.plan.warmup_ms) || null;
    card.append(h('p', { class: 'note', text: '分位数按 1 µs 分桶向上取整；最大值为精确值。▲ 表示该最大值是单个孤立尖峰（远高于其余样本，悬停可看时刻与 CPU），仍计入统计。' +
      (wm != null ? `“预热期最大”是每个工况开头 ${wm} ms 内的最大值，这段时间不计入统计。` : '') +
      '影响等级按 P99.9（不含深度睡眠唤醒）相对空载的倍数：<1.25 或增加不到 3 µs 为无明显影响，<2 轻度，<5 中度，≥5 严重。' }));
    return card;
  }

  function ccdfOn(points, max, grid) {
    // Step lookup of P(latency > x); null beyond the maximum.
    const out = [];
    let i = -1;
    for (const x of grid) {
      if (max != null && x >= max) { out.push(null); continue; }
      while (i + 1 < points.length && points[i + 1][0] <= x) i++;
      out.push(i < 0 ? 1 : points[i][1]);
    }
    return out;
  }
  function logGrid(lo, hi, n) {
    const g = [];
    for (let k = 0; k < n; k++) g.push(lo * Math.pow(hi / lo, k / (n - 1)));
    return g;
  }
  function ccdfChart(canvas, series, opts) {
    const p = pal();
    const maxX = Math.max(10, ...series.map((s) => (s.max || 1))) * 1.15;
    const grid = logGrid(1, maxX, 140);
    let minP = 1;
    for (const s of series) for (const pt of s.points) minP = Math.min(minP, pt[1]);
    minP = Math.pow(10, Math.floor(Math.log10(Math.max(minP, 1e-9))));
    const datasets = series.map((s) => ({
      label: s.label, data: ccdfOn(s.points, s.max, grid), borderColor: s.color, backgroundColor: s.color,
      borderWidth: 2, pointRadius: 0, pointHoverRadius: 4, stepped: 'before', spanGaps: false, tension: 0,
    }));
    return makeChart(canvas, {
      type: 'line',
      data: { labels: grid, datasets },
      options: baseOptions(p, {
        scales: {
          x: axis(p, { type: 'logarithmic', min: 1, max: maxX, title: '到期延迟', ticks: { color: p.ink2, font: { size: 11.5 }, callback: opts && opts.compact ? logUsTick10 : logUsTick, maxRotation: 0, autoSkip: true } }),
          y: axis(p, { type: 'logarithmic', min: minP, max: 1, title: opts && opts.ytitle === false ? undefined : '超过该延迟的比例', ticks: { color: p.ink2, font: { size: 11.5 }, callback: probTick } }),
        },
        plugins: {
          legend: { display: false },
          tooltip: { enabled: false, external: externalTooltip((pt) => '延迟 > ' + us(grid[pt.dataIndex]), (v) => (v >= 0.01 ? pct(v, 2) : v.toExponential(1))) },
          budgetLine: { value: D.meta.budget_us || 0, axis: 'x' },
        },
      }),
    });
  }

  function vsBaselineCard() {
    const card = h('section', { class: 'card', 'aria-labelledby': 'h-vs' },
      h('header', {}, h('div', {}, h('h2', { id: 'h-vs', text: '压力与空载对比' }),
        h('p', { text: '每张小图比较一种压力（蓝色）与空载基线（灰色）的延迟分布：横轴为到期延迟，纵轴为超过该延迟的样本比例，两轴都是对数刻度。曲线越靠右、尾部越长，说明该压力下的延迟越大、越不稳定。' }))));
    const base = cur('idle');
    const p = pal();
    const grid = h('div', { class: 'grid-4' });
    const list = stress.filter((sc) => cur(sc));
    if (!base || !list.length) { card.append(h('p', { class: 'empty', text: '需要空载和至少一种压力工况。' })); return card; }
    const ptsKey = S.deep === 'exclude' ? 'ccdf_nd' : 'ccdf';
    for (const sc of list) {
      const c = cur(sc);
      const imp = (D.impact[`${S.backend}|${S.period}|${S.group}`] || []).find((r) => r.scenario === sc);
      const b999 = m(base, 'p999'), c999 = m(c, 'p999');
      const mini = h('div', { class: 'mini' },
        h('h3', {}, sLabel(sc), imp ? badge(imp.level, L.impact[imp.level]) : null),
        h('div', { class: 'meta', text: `P99.9 ${us(b999)} → ${us(c999)}${b999 && c999 ? '（×' + nf1.format(c999 / b999) + '）' : ''} · 最大 ${us(m(base, 'max'))} → ${us(m(c, 'max'))}` }));
      const blk = chartBlock('h-180', [{ label: '空载', color: p.base }, { label: sLabel(sc), color: p.s[0] }], () => simpleTable(
        ['分位数', '空载', sLabel(sc)], [['P50', 'p50'], ['P90', 'p90'], ['P99', 'p99'], ['P99.9', 'p999'], ['P99.99', 'p9999'], ['最大值', 'max']]
          .map(([t, k]) => [t, us(m(base, k)), us(m(c, k))])));
      mini.append(blk.wrap, h('div', { class: 'chart-tools' }, tableToggle(blk.wrap)));
      grid.append(mini);
      requestAnimationFrame(() => ccdfChart(blk.canvas, [
        { label: '空载', points: base[ptsKey], max: m(base, 'max'), color: p.base },
        { label: sLabel(sc), points: c[ptsKey], max: m(c, 'max'), color: p.s[0] },
      ], { ytitle: false, compact: true }));
    }
    card.append(grid);
    return card;
  }

  function ladderCard() {
    const p = pal();
    const rows = dims.scenarios.filter((sc) => cur(sc));
    const card = h('section', { class: 'card', 'aria-labelledby': 'h-lad' });
    const keys = [['p99', 'P99'], ['p999', 'P99.9'], ['max', '最大值']];
    const blk = chartBlock('h-260', keys.map(([, t], i) => ({ label: t, color: p.ord[i], box: true })), () => simpleTable(
      ['工况', 'P99 µs', 'P99.9 µs', '最大值 µs'], rows.map((sc) => [sLabel(sc), ...keys.map(([k]) => num(m(cur(sc), k)))])));
    card.append(h('header', {}, h('div', {}, h('h2', { id: 'h-lad', text: '分位数随压力的变化' }),
      h('p', { text: '同一测量路径下各工况的 P99、P99.9 与最大值（纵轴对数刻度）。三根柱之间的距离反映尾部有多长。' })),
      h('div', { class: 'chart-tools' }, tableToggle(blk.wrap))), blk.wrap);
    if (!rows.length) return card;
    requestAnimationFrame(() => makeChart(blk.canvas, {
      type: 'bar',
      data: {
        labels: rows.map(sLabel),
        datasets: keys.map(([k, t], i) => ({ label: t, data: rows.map((sc) => m(cur(sc), k)), backgroundColor: p.ord[i],
          borderRadius: 4, borderSkipped: 'bottom', maxBarThickness: 18, barPercentage: 0.82, categoryPercentage: 0.7 })),
      },
      options: baseOptions(p, {
        scales: {
          x: axis(p, { grid: { display: false }, ticks: { color: p.ink2, font: { size: 11.5 }, maxRotation: 0, autoSkip: false } }),
          y: axis(p, { type: 'logarithmic', min: 1, title: '到期延迟', ticks: { color: p.ink2, font: { size: 11.5 }, callback: logUsTick } }),
        },
        plugins: { tooltip: { enabled: false, external: externalTooltip((pt) => pt.label, (v) => us(v)) },
          budgetLine: { value: D.meta.budget_us || 0, axis: 'y' } },
      }),
    }));
    return card;
  }

  function pathsCard() {
    const card = h('section', { class: 'card', 'aria-labelledby': 'h-path' },
      h('header', {}, h('div', {}, h('h2', { id: 'h-path', text: '测量路径对比' }),
        h('p', { text: `同一工况下四条定时路径的 ${METRICS[S.metric]}（${gLabel(S.group)}，周期 ${S.period} µs）。硬中断路径只含中断与定时器硬件开销；内核软定时器与 timerfd 经定时器软中断线程 ${tthread()}（测试期间为实时线程）；实时线程路径是应用实际得到的唤醒延迟。` }))));
    const rows = dims.scenarios;
    const vals = [];
    for (const sc of rows) for (const be of dims.backends) { const v = m(cell(be, S.period, S.group, sc), S.metric); if (v) vals.push(v); }
    if (!vals.length) { card.append(h('p', { class: 'empty', text: '没有数据。' })); return card; }
    const lo = Math.min(...vals), hi = Math.max(...vals);
    card.append(h('div', { class: 'table-wrap' }, h('table', { class: 'data' },
      h('thead', {}, h('tr', {}, h('th', { text: '工况' }), dims.backends.map((b) => h('th', { class: 'num', text: bLabel(b) + ' µs' })))),
      h('tbody', {}, rows.map((sc) => h('tr', { class: sc === 'idle' ? 'base' : '' }, h('td', { class: 'rowlabel', text: sLabel(sc) }),
        dims.backends.map((be) => { const v = m(cell(be, S.period, S.group, sc), S.metric); return h('td', { class: 'num heat', style: heatStyle(v, lo, hi), text: num(v) }); })))))));
    card.append(h('div', { class: 'note' }, dims.backends.map((b) => h('div', {}, h('b', { text: bLabel(b) + '：' }), L.backend_desc[b] || ''))));
    return card;
  }

  function deepCard() {
    const env = D.meta.env || {};
    const idle = env.cpuidle || {};
    const p = pal();
    const card = h('section', { class: 'card', 'aria-labelledby': 'h-deep' });
    const deepStates = (idle.states || []).filter((s) => s.class === 'deep');
    const intro = idle.driver && idle.driver !== 'none'
      ? `CPU 空闲时由 ${idle.driver} 驱动、${idle.governor || ''} 策略选择睡眠深度。` + (deepStates.length
        ? `深度睡眠状态：${deepStates.map((s) => `${s.name}（退出延迟 ${s.latency_us} µs，最短驻留 ${s.residency_us} µs）`).join('、')}。`
          + deepStates.filter((s) => (s.disabled_cpus || []).length).map((s) => `${s.name} 在 CPU ${cpuList(s.disabled_cpus)} 上已关闭。`).join('')
        : '没有退出延迟超过 10 µs 的状态。')
      : '该系统没有启用 cpuidle 驱动，CPU 空闲时只执行 WFI（浅睡眠）。';
    card.append(h('header', {}, h('div', {}, h('h2', { id: 'h-deep', text: '深度睡眠的影响' }),
      h('p', { text: intro + ' 每个样本在采集时标记 CPU 在计划时刻所处的状态：CPU 忙、浅睡眠（WFI）或深度睡眠。从深度睡眠唤醒要先恢复 CPU 供电与上下文，延迟明显偏大；这些样本在其他章节默认不计入，在这里单独分析。每个工况开头的预热周期不参与统计（长时间空闲后的第一次唤醒必然来自深度睡眠）。' }))));
    const rows = dims.scenarios.filter((sc) => cur(sc));
    if (!rows.length) { card.append(h('p', { class: 'empty', text: '没有数据。' })); return card; }
    if (!rows.some((sc) => (cur(sc).classes.deep || {}).count)) {
      card.append(h('p', { class: 'note', text: '本次测量期间没有从深度睡眠唤醒的样本，原因见“结论”中的“深度睡眠”一条；下面各曲线因此基本重合。' }));
    }
    const classes = ['busy', 'shallow', 'deep'];
    const colors = { busy: p.s[0], shallow: p.s[2], deep: p.s[1] };
    const share = h('div', {});
    const blk = chartBlock('h-220', classes.map((c) => ({ label: L.classes[c], color: colors[c], box: true })), () => simpleTable(
      ['工况', ...classes.map((c) => L.classes[c])], rows.map((sc) => [sLabel(sc), ...classes.map((c) => pct(cur(sc).classes[c].share))])));
    share.append(h('h3', { class: 'subhead', text: '各工况样本的唤醒来源占比' }), blk.wrap,
      h('div', { class: 'chart-tools' }, tableToggle(blk.wrap)));
    requestAnimationFrame(() => makeChart(blk.canvas, {
      type: 'bar',
      data: {
        labels: rows.map(sLabel),
        datasets: classes.map((c) => ({ label: L.classes[c], data: rows.map((sc) => +(cur(sc).classes[c].share * 100).toFixed(3)),
          backgroundColor: colors[c], borderColor: p.surface, borderWidth: { left: 0, right: 2, top: 0, bottom: 0 }, borderSkipped: false,
          maxBarThickness: 18 })),
      },
      options: baseOptions(p, {
        indexAxis: 'y',
        interaction: { mode: 'index', intersect: false, axis: 'y' },
        scales: {
          x: axis(p, { stacked: true, min: 0, max: 100, ticks: { color: p.ink2, font: { size: 11.5 }, callback: (v) => v + '%' } }),
          y: axis(p, { stacked: true, grid: { display: false }, ticks: { color: p.ink2, font: { size: 11.5 } } }),
        },
        plugins: { tooltip: { enabled: false, external: externalTooltip((pt) => pt.label, (v) => (v > 0 && v < 0.1 ? '<0.1' : nf1.format(v)) + '%') } },
      }),
    }));
    // latency by class for the baseline and the selected scenario list
    const classRows = (list) => list.flatMap((sc) => classes.filter((c) => cur(sc).classes[c].count).map((c, i) => {
      const x = cur(sc).classes[c];
      return h('tr', {}, h('td', { class: 'rowlabel', text: i === 0 ? sLabel(sc) : '' }), h('td', {}, h('span', { class: 'legend', style: 'margin:0' },
        h('span', {}, h('i', { class: 'box', style: `background:${colors[c]}` }), L.classes[c]))),
      h('td', { class: 'num', text: count(x.count) }), h('td', { class: 'num', text: pct(x.share) }), h('td', { class: 'num', text: num(x.p50) }),
      h('td', { class: 'num', text: num(x.p99) }), h('td', { class: 'num', text: num(x.max) }), h('td', { class: 'num', text: x.wake_mean == null ? '—' : num(x.wake_mean) }));
    }));
    const classHead = () => h('thead', {}, h('tr', {}, ['工况', '唤醒来源', '样本', '占比', 'P50 µs', 'P99 µs', '最大 µs', '中断到运行 µs'].map((t, i) => h('th', { class: i > 1 ? 'num' : '', text: t }))));
    const baseRows = rows.filter((sc) => sc === 'idle' || sc === 'idle-nodeep');
    const otherRows = rows.filter((sc) => !baseRows.includes(sc));
    const tbl = h('div', {}, h('table', { class: 'data' }, classHead(), h('tbody', {}, classRows(baseRows.length ? baseRows : rows))),
      otherRows.length && baseRows.length ? h('details', { class: 'fold', style: 'margin-top:6px' }, h('summary', { text: `展开压力工况（${otherRows.length} 个）` }),
        h('table', { class: 'data' }, classHead(), h('tbody', {}, classRows(otherRows)))) : null);
    const idleC = cur('idle'), nodeep = cur('idle-nodeep');
    const ccdfWrap = h('div', {});
    if (idleC) {
      const series = [{ label: '空载 · 全部样本', points: idleC.ccdf, max: idleC.max, color: p.s[0] },
        { label: '空载 · 不含深度睡眠唤醒', points: idleC.ccdf_nd, max: idleC.nd_max, color: p.s[2] }];
      if (nodeep) series.push({ label: '空载 · 禁止深度睡眠', points: nodeep.ccdf, max: nodeep.max, color: p.s[1] });
      const cb = chartBlock('h-220', series.map((s) => ({ label: s.label, color: s.color })), () => simpleTable(['分位数', ...series.map((s) => s.label)],
        [['P50', 'p50'], ['P99', 'p99'], ['P99.9', 'p999'], ['最大值', 'max']].map(([t, k]) => [t, us(idleC[k]), us(idleC['nd_' + k] ?? idleC[k]), ...(nodeep ? [us(nodeep[k])] : [])])));
      ccdfWrap.append(h('h3', { class: 'subhead', text: '空载延迟分布：深度睡眠的贡献' }), cb.wrap,
        h('div', { class: 'chart-tools' }, tableToggle(cb.wrap)));
      requestAnimationFrame(() => ccdfChart(cb.canvas, series));
    }
    card.append(h('div', { class: 'grid-2' }, share, ccdfWrap), h('div', { class: 'table-wrap', style: 'margin-top:14px' }, tbl),
      h('p', { class: 'note', text: '“中断到运行”是 CPU 退出睡眠到代码开始执行的平均时间，只对睡眠中被唤醒的样本有意义。阻止深度睡眠的方法：实时程序运行期间打开 /dev/cpu_dma_latency 并写入 0，或写 1 到实时核的 /sys/devices/system/cpu/cpuN/cpuidle/stateK/disable。代价是空闲功耗与温度上升。' }));
    return card;
  }

  function timelineCard() {
    const p = pal();
    const cases = Object.values(D.timelines).filter((t) => t.backend === S.backend && t.period === S.period)
      .sort((a, b) => a.index - b.index);
    const card = h('section', { class: 'card', 'aria-labelledby': 'h-tl' });
    if (!cases.length) { card.append(h('header', {}, h('h2', { id: 'h-tl', text: '时间线' })), h('p', { class: 'empty', text: '没有数据。' })); return card; }
    if (!S.tlCase || !cases.find((c) => String(c.index) === String(S.tlCase))) {
      const pick = cases.find((c) => c.scenario === 'mixed') || cases.find((c) => c.scenario !== 'idle') || cases[0];
      S.tlCase = String(pick.index);
    }
    const t = D.timelines[S.tlCase];
    const sel = h('select', { 'aria-label': '工况', onchange: (e) => { S.tlCase = e.target.value; rerender(); } },
      cases.map((c) => h('option', { value: String(c.index), selected: String(c.index) === S.tlCase ? true : null, text: `${sLabel(c.scenario)} · 第 ${c.repeat} 轮（#${c.index}）` })));
    card.append(h('header', {}, h('div', {}, h('h2', { id: 'h-tl', text: '时间线' }),
      h('p', { text: '逐秒的最大延迟与同一时刻的系统状态。几张图共用时间轴，便于把延迟尖峰与压力、温度、睡眠对应起来。' })), sel));
    const kind = kindOf(S.group) === 'isolation' ? 'isolation' : 'type';
    const groups = Object.keys(t.groups).filter((g) => kindOf(g) === kind);
    const gs = groups.length ? groups : Object.keys(t.groups);
    const colors = gs.map((g, i) => p.s[i % 2]);
    const secs = (t.groups[gs[0]] || { max: [] }).max.map((_, i) => i + 0.5);
    const telT = ((t.telemetry && t.telemetry.t) || []).filter((v) => v != null);
    const xmax = Math.max(secs.length, Math.round(Math.max(0, ...telT)));   // samples land a few ms after each second
    function line(title, series, opts) {
      const blk = chartBlock(opts.h || 'h-180', series.length > 1 ? series.map((s) => ({ label: s.label, color: s.color })) : null,
        () => simpleTable(['秒', ...series.map((s) => s.label)], opts.x.map((x, i) => [num(x), ...series.map((s) => s.data[i] == null ? '—' : opts.fmt(s.data[i]))])));
      const box = h('div', {}, h('div', { style: 'display:flex;justify-content:space-between;align-items:center' },
        h('h3', { class: 'subhead', text: title }), tableToggle(blk.wrap)), blk.wrap);
      requestAnimationFrame(() => makeChart(blk.canvas, {
        type: 'line',
        data: { labels: opts.x, datasets: series.map((s) => ({ label: s.label, data: s.data, borderColor: s.color, backgroundColor: s.color, borderWidth: 2, pointRadius: 0, pointHoverRadius: 4, tension: 0, spanGaps: true })) },
        options: baseOptions(p, {
          scales: {
            x: axis(p, { type: 'linear', min: 0, max: Math.max(1, xmax), title: opts.xtitle || '时间（秒）', ticks: { color: p.ink2, font: { size: 11.5 }, maxRotation: 0 } }),
            y: axis(p, Object.assign({ title: opts.ytitle, ticks: { color: p.ink2, font: { size: 11.5 }, callback: opts.tick } }, opts.y || {})),
          },
          plugins: { tooltip: { enabled: false, external: externalTooltip((pt) => `第 ${num(opts.x[pt.dataIndex])} 秒`, (v) => opts.fmt(v)) },
            budgetLine: { value: opts.budget || 0, axis: 'y' } },
        }),
      }));
      return box;
    }
    const key = S.deep === 'exclude' ? 'max_nd' : 'max';
    const parts = [];
    parts.push(line('每秒最大延迟', gs.map((g, i) => ({ label: gLabel(g), color: colors[i], data: t.groups[g][key] })),
      { x: secs, fmt: us, ytitle: '到期延迟', y: { type: 'logarithmic', min: 1 }, tick: logUsTick, budget: D.meta.budget_us }));
    const tel = t.telemetry || {};
    if (tel.t && tel.t.length) {
      const utilGroups = Object.keys(tel.util || {}).filter((g) => gs.indexOf(g) >= 0);
      if (utilGroups.length) parts.push(line('CPU 利用率', utilGroups.map((g, i) => ({ label: gLabel(g), color: colors[i] || p.s[i % 2], data: tel.util[g] })),
        { x: tel.t, fmt: (v) => nf1.format(v) + '%', ytitle: '%', y: { min: 0, max: 100 }, tick: (v) => v + '%' }));
      const dg = Object.keys(tel.deep_idle || {}).filter((g) => gs.indexOf(g) >= 0);
      if (dg.some((g) => tel.deep_idle[g].some((v) => v > 0))) parts.push(line('处于深度睡眠的时间比例', dg.map((g, i) => ({ label: gLabel(g), color: colors[i] || p.s[i % 2], data: tel.deep_idle[g] })),
        { x: tel.t, fmt: (v) => nf1.format(v) + '%', ytitle: '%', y: { min: 0, max: 100 }, tick: (v) => v + '%' }));
      if (tel.temp && tel.temp.some((v) => v != null)) {
        // Sensors step by about 1 °C: keep at least a 6 °C span so one step does not look like a swing.
        const tv = tel.temp.filter((v) => v != null);
        const mid = (Math.min(...tv) + Math.max(...tv)) / 2;
        const span = Math.max(...tv) - Math.min(...tv) < 6 ? { suggestedMin: Math.floor(mid - 3), suggestedMax: Math.ceil(mid + 3) } : {};
        parts.push(line('最高温度', [{ label: '温度', color: p.s[0], data: tel.temp }],
          { x: tel.t, fmt: (v) => nf1.format(v) + ' °C', ytitle: '°C', y: span, tick: (v) => nf1.format(v) }));
      }
      if (tel.ctxt && tel.ctxt.some((v) => v != null)) parts.push(line('上下文切换次数（每秒）', [{ label: '上下文切换', color: p.s[0], data: tel.ctxt }],
        { x: tel.t, fmt: (v) => nf0.format(v), ytitle: '次/秒', y: { min: 0 }, tick: compactTick }));
      if (tel.intr && tel.intr.some((v) => v != null)) parts.push(line('中断次数（每秒）', [{ label: '中断', color: p.s[0], data: tel.intr }],
        { x: tel.t, fmt: (v) => nf0.format(v), ytitle: '次/秒', y: { min: 0 }, tick: compactTick }));
    }
    // Three columns; the latency chart widens so that the last row is never left with a single chart.
    if (parts.length % 3 === 2) parts[0].className = 'wide';
    else if (parts.length % 3 === 1 && parts.length > 1) parts[0].className = 'full';
    card.append(h('div', { class: 'grid-tl' }, parts));
    const loads = Object.entries(t.loads || {});
    if (loads.length) card.append(h('p', { class: 'note', text: '本工况压力强度：' + loads.map(([k, v]) => `${L.loads[k] || k} ${nf1.format(v.per_s)} ${unitLabel(v.unit)}/秒（${v.workers} 个进程）`).join('；') }));
    return card;
  }

  function perCpuCard() {
    const card = h('section', { class: 'card', 'aria-labelledby': 'h-cpu' },
      h('header', {}, h('div', {}, h('h2', { id: 'h-cpu', text: '各 CPU 核' }),
        h('p', { text: `每个核在各工况下的 ${METRICS[S.metric]}（${bLabel(S.backend)}，周期 ${S.period} µs，${S.deep === 'exclude' ? '不含' : '含'}深度睡眠唤醒的样本）。` }))));
    const cpus = (dims.group_cpus[allGroup] || dims.group_cpus[dims.groups[0]] || []);
    const groupOf = {};
    for (const g of typeGroups) for (const c of dims.group_cpus[g]) groupOf[c] = g;
    const isoSet = new Set((D.meta.env || {}).isolated_cpus || []);
    const key = S.deep === 'exclude' ? ND[S.metric] : S.metric;
    const vals = [];
    for (const sc of dims.scenarios) { const pc = D.per_cpu[`${S.backend}|${S.period}|${sc}`] || {}; for (const c of cpus) { const v = (pc[c] || {})[key]; if (v) vals.push(v); } }
    if (!vals.length) { card.append(h('p', { class: 'empty', text: '没有数据。' })); return card; }
    const lo = Math.min(...vals), hi = Math.max(...vals);
    card.append(h('div', { class: 'table-wrap' }, h('table', { class: 'data' },
      h('thead', {}, h('tr', {}, h('th', { text: 'CPU' }), dims.scenarios.map((sc) => h('th', { class: 'num', text: sLabel(sc) })))),
      h('tbody', {}, cpus.map((c) => h('tr', {}, h('td', { class: 'rowlabel', text: `CPU ${c}${groupOf[c] ? ' · ' + groupOf[c] : ''}${isoSet.has(c) ? ' · 隔离' : ''}` }),
        dims.scenarios.map((sc) => { const v = ((D.per_cpu[`${S.backend}|${S.period}|${sc}`] || {})[c] || {})[key]; return h('td', { class: 'num heat', style: heatStyle(v, lo, hi), text: num(v) }); })))))));
    card.append(h('p', { class: 'note', text: '同一组内某个核明显偏高时，先看“最坏样本”一节该核的尖峰时刻，再对照时间线中的压力与中断。' }));
    return card;
  }

  function outlierCard() {
    const card = h('section', { class: 'card', 'aria-labelledby': 'h-out' });
    const avail = dims.scenarios.filter((sc) => (D.outliers[`${S.backend}|${S.period}|${sc}`] || []).length);
    if (!avail.length) { card.append(h('header', {}, h('h2', { id: 'h-out', text: '最坏样本' })), h('p', { class: 'empty', text: '没有数据。' })); return card; }
    if (!S.outScen || !avail.includes(S.outScen)) {
      S.outScen = avail.reduce((a, sc) => ((D.outliers[`${S.backend}|${S.period}|${sc}`][0] || {}).late > ((D.outliers[`${S.backend}|${S.period}|${a}`][0] || {}).late || 0) ? sc : a), avail[0]);
    }
    const sel = h('select', { 'aria-label': '工况', onchange: (e) => { S.outScen = e.target.value; rerender(); } },
      avail.map((sc) => h('option', { value: sc, selected: sc === S.outScen ? true : null, text: sLabel(sc) })));
    card.append(h('header', {}, h('div', {}, h('h2', { id: 'h-out', text: '最坏样本' }),
      h('p', { text: '各核记录的延迟最大的样本（所有轮次合并），可据此定位尖峰发生的时刻与唤醒来源。时间相对该工况测量开始。' })), sel));
    const rows = D.outliers[`${S.backend}|${S.period}|${S.outScen}`] || [];
    card.append(h('div', { class: 'table-wrap' }, simpleTable(['#', 'CPU', '轮次', '时刻 秒', '延迟 µs', '唤醒来源', '睡眠状态', '中断到运行 µs'],
      rows.map((r, i) => [String(i + 1), String(r.cpu), String(r.repeat), r.t.toFixed(3), num(r.late), L.classes[r.cls] || r.cls, r.state >= 0 ? `state${r.state}` : '—', r.wake == null ? '—' : num(r.wake)]), 3)));
    return card;
  }

  function loadsCard() {
    const card = h('section', { class: 'card', 'aria-labelledby': 'h-load' },
      h('header', {}, h('div', {}, h('h2', { id: 'h-load', text: '压力强度' }),
        h('p', { text: '各工况实际达到的压力（测量窗口内的平均速率，所有测量路径与轮次合并）。用于确认压力确实生效，也便于与业务负载对比。' }))));
    const kinds = ['cpu', 'memory', 'sched', 'udp', 'disk'];
    const rows = dims.scenarios.filter((sc) => D.loads[sc]);
    if (!rows.length) { card.append(h('p', { class: 'empty', text: '只有空载工况。' })); return card; }
    card.append(h('div', { class: 'table-wrap' }, simpleTable(['工况', ...kinds.map((k) => L.loads[k])], rows.map((sc) => [sLabel(sc),
      ...kinds.map((k) => { const v = D.loads[sc][k]; return v ? `${nf1.format(v.per_s)} ${unitLabel(v.unit)}/秒 · ${v.workers}` : '—'; })]))));
    card.append(h('p', { class: 'note', text: '“· N” 为该类压力的进程数。计算、内存复制以 MiB/s 计；线程交接以往返次数计；UDP 以收发成功的报文计；eMMC 以“写入 + 同步 + 读回比对”完整事务计。' }));
    const fails = Object.entries(D.load_failures || {}).filter(([, v]) => v.length);
    if (fails.length) card.append(h('p', { class: 'note', text: '压力进程失败：' + fails.map(([k, v]) => `${sLabel(k)}（${v.join('、')}）`).join('；') }));
    return card;
  }

  function maskCpus(mask) {   // "0f" or "00000000,000000ff" -> [0, 1, 2, 3]
    const hex = String(mask || '').replace(/[,\s]/g, ''), out = [];
    for (let i = 0; i < hex.length; i++) {
      const v = parseInt(hex[hex.length - 1 - i], 16);
      for (let b = 0; b < 4; b++) if (v & (1 << b)) out.push(i * 4 + b);
    }
    return out;
  }
  const mhz = (hz) => (hz && !Number.isNaN(+hz) ? Math.round(+hz / 1e6) : '?');

  function kconfigBlock() {
    const kc = (D.meta.board || {}).kconfig;
    if (!kc || !kc.values || !L.kconfig) return null;
    const COST = { heavy: ['serious', '开销明显'], light: ['warning', '开销较小'], idle: ['neutral', '不用时几乎无开销'] };
    const isOn = (v) => v != null && v !== '' && v !== 'n';
    const keys = Object.keys(L.kconfig);
    const dbg = keys.filter((k) => (L.kconfig[k].cost === 'heavy' || L.kconfig[k].cost === 'light') && isOn(kc.values[k]));
    const rows = keys.map((k) => {
      const info = L.kconfig[k], v = kc.values[k];
      return h('tr', {}, h('td', { style: 'font-family:var(--mono)', text: 'CONFIG_' + k }), h('td', { text: isOn(v) ? v : '未设置' }),
        h('td', {}, info.cost && isOn(v) ? badge(COST[info.cost][0], COST[info.cost][1]) : null),
        h('td', { class: 'muted', text: info.desc }));
    });
    return h('details', { class: 'fold', style: 'margin-top:14px' },
      h('summary', { text: `内核配置（读自板上 ${kc.source}）：` + (dbg.length ? `打开了 ${dbg.length} 项有运行开销的调试选项（${dbg.join('、')}）` : '没有有运行开销的调试选项') }),
      h('div', { class: 'table-wrap' }, h('table', { class: 'data' },
        h('thead', {}, h('tr', {}, ['选项', '设置', '调试开销', '说明'].map((t) => h('th', { text: t })))),
        h('tbody', {}, rows))));
  }

  function envCard() {
    const env = D.meta.env || {}, plan = D.meta.plan || {};
    const groups = {};
    for (const c of env.cpus || []) (groups[c.group] = groups[c.group] || []).push(c.cpu);
    const kv = (pairs) => h('dl', { class: 'kv' }, pairs.filter(([, v]) => v != null && v !== '').flatMap(([k, v]) => [h('dt', { text: k }), h('dd', { text: String(v) })]));
    const states = (env.cpuidle && env.cpuidle.states) || [];
    const card = h('section', { class: 'card', 'aria-labelledby': 'h-env' },
      h('header', {}, h('div', {}, h('h2', { id: 'h-env', text: '测试环境与方法' }))),
      h('div', { class: 'grid-2' },
        h('div', {}, h('h3', { class: 'subhead', text: '板子' }), kv([
          ['型号', env.model], ['内核', `${env.kernel_release || ''} ${env.kernel_version || ''}`], ['实时内核', env.realtime === '1' ? '是（PREEMPT_RT）' : env.realtime],
          ['CPU 分组', Object.entries(groups).map(([g, c]) => `${g}: ${c.join(',')}`).join('；')],
          ['隔离核（isolcpus）', env.isolated_cpus ? (env.isolated_cpus.length ? cpuList(env.isolated_cpus) : '无') : null],
          ['nohz_full', 'nohz_full' in env ? (env.nohz_full && env.nohz_full !== '(null)' ? env.nohz_full : '无') : null],
          ['中断默认送往', env.irq_default_affinity ? `CPU ${cpuList(maskCpus(env.irq_default_affinity))}（掩码 ${env.irq_default_affinity}）` : null],
          ['调频', (env.cpufreq || []).map((p) => `${p.policy} ${p.governor} ${Math.round((+p.cur_khz || 0) / 1000)} MHz`).join('；')],
          ['设备调频（devfreq）', env.devfreq ? (env.devfreq.map((d) => `${d.name} ${d.governor} ${mhz(d.cur_freq)} MHz`
            + ((d.available || '').trim().split(/\s+/).length > 1 ? `（可选 ${(d.available || '').trim().split(/\s+/).map(mhz).join('/')} MHz）` : '')).join('；') || '无') : null],
          ['睡眠管理', env.cpuidle ? `${env.cpuidle.driver || 'none'} / ${env.cpuidle.governor || ''}` : ''],
          ['深度睡眠已关闭', (env.cpuidle && env.cpuidle.states || []).some((s) => 'disabled_cpus' in s)
            ? (env.cpuidle.states.filter((s) => s.class === 'deep' && (s.disabled_cpus || []).length)
              .map((s) => `${s.name}：CPU ${cpuList(s.disabled_cpus)}`).join('；') || '无') : null],
          ['定时器软中断线程', env.timer_thread ? (env.timer_thread === 'ktimers' ? 'ktimers（每核一个，SCHED_FIFO 1）' : 'ksoftirqd（内核没有定时器线程）') : null],
          ['实时带宽限制', env.sched_rt_runtime_us ? (String(env.sched_rt_runtime_us).trim() === '-1' ? '关闭（-1）' : `${env.sched_rt_runtime_us} / ${env.sched_rt_period_us} µs`) : ''],
          ['时钟源', env.clocksource], ['内核命令行', env.cmdline],
          ['网口（测试开始时）', env.net_links ? (env.net_links.filter((l) => l.physical).map((l) => `${l.name} ${linkText(l.state, l.why)}`
            + (l.control ? '（电脑经此连接）' : '')).join('；') || '无') : null],
          ['测试工具', `板端 ${env.tool_version || ''}，电脑端 ${D.meta.desktop_version || ''}`]])),
        h('div', {}, h('h3', { class: 'subhead', text: '测试计划' }), kv([
          ['工况', (plan.scenarios || []).map(sLabel).join('、')], ['测量路径', (plan.backends || []).map(bLabel).join('、')],
          ['周期', (plan.periods_us || []).map((x) => x + ' µs').join('、')], ['每个工况', `${plan.seconds} 秒；压力先预热 ${plan.warmup_s} 秒；测量开头 ${plan.warmup_ms != null ? plan.warmup_ms + ' ms' : plan.warmup_ticks + ' 个周期'} 单独记录、不计入统计`],
          ['重复', `${plan.repeats} 轮`], ['实时优先级', `测量线程 SCHED_FIFO ${plan.priority}；软定时器路径 ${tthread()} 提升为 FIFO ${plan.soft_priority}`],
          ['测量核', cpuList(plan.cpus)], ['压力核', cpuList(plan.load_cpus)],
          ['内存压力缓冲', `${plan.memory_mib} MiB × 2 / 进程`], ['eMMC 压力', `${plan.io_kib} KiB 块，${plan.io_mib} MiB 范围，目录 ${plan.io_dir}`],
          ['门限', plan.budget_us ? plan.budget_us + ' µs' : '未设置']]))),
      states.length ? h('div', { class: 'table-wrap', style: 'margin-top:14px' }, h('table', { class: 'data' },
        h('thead', {}, h('tr', {}, ['睡眠状态', '说明', '退出延迟 µs', '最短驻留 µs', '归类'].map((t, i) => h('th', { class: i === 2 || i === 3 ? 'num' : '', text: t })))),
        h('tbody', {}, states.map((s) => h('tr', {}, h('td', { text: `state${s.index} ${s.name}` }), h('td', { text: s.desc }),
          h('td', { class: 'num', text: String(s.latency_us) }), h('td', { class: 'num', text: String(s.residency_us) }),
          h('td', {}, badge(s.class === 'deep' ? 'serious' : 'neutral', s.class === 'deep' ? '深度睡眠' : '浅睡眠'))))))) : null,
      kconfigBlock(),
      h('div', { class: 'note' },
        h('p', { text: '到期延迟：定时器计划时刻到回调或线程实际开始执行之间的时间。所有测量核按同一绝对时间表运行；一次唤醒跨过多个周期时记一个样本与若干“错过周期”。' }),
        h('p', { text: '唤醒来源标记：内核模块在 cpu_idle 跟踪点记录每个核最近一次进入与退出睡眠的时刻和状态；计划时刻落在某次睡眠之内的样本，即标记为从该状态唤醒。' }),
        h('p', { text: '压力进程以普通调度运行在压力核上；测量线程为 SCHED_FIFO 并锁定内存。软定时器与 timerfd 路径在测试期间把对应核的定时器软中断线程（有定时器线程的内核为 ktimers，否则为 ksoftirqd）提升为实时线程，结束后恢复。' })));
    return card;
  }

  function linkText(state, why) {
    if (state === 'up') return '有链路';
    if (state === 'absent') return '已移除';
    return { carrier: '无链路（对端）', admin: '已关闭', dormant: '未就绪' }[why] || '无链路';
  }

  function linksBlock() {   // link changes of the hardware ports during the cases (runner 1.5.0 and later)
    const L = D.links;
    if (!L) return null;
    const ports = {};
    L.interfaces.forEach((i) => { if (i.physical) ports[i.name] = i; });
    const byIdx = {};
    D.cases.forEach((c) => { byIdx[c.index] = c; });
    const rows = [];
    Object.keys(L.cases).sort((a, b) => a - b).forEach((idx) => {
      L.cases[idx].forEach((r) => {
        if (!ports[r.name] || (!r.events.length && !r.down_s)) return;
        const c = byIdx[idx] || {};
        rows.push(h('tr', {}, h('td', { text: idx }), h('td', { text: `${sLabel(c.scenario)} · ${bLabel(c.backend)}` }),
          h('td', { text: r.name + (ports[r.name].control ? '（电脑经此连接）' : '') }),
          h('td', { text: linkText(r.at_start, '') }),
          h('td', { text: r.events.map((e) => `${e[0] == null ? '' : (e[0] >= 0 ? '+' : '') + e[0].toFixed(1) + ' 秒 '}${linkText(e[1], e[2])}`).join('，') }),
          h('td', { class: 'num' }, r.down_s ? badge('warning', r.down_s.toFixed(1)) : '0')));
      });
    });
    const head = h('thead', {}, h('tr', {}, ['#', '工况', '网口', '工况开始时', '变化（相对测量开始）', '测量期间断开 秒']
      .map((t, i) => h('th', { class: i === 5 ? 'num' : '', text: t }))));
    return h('div', { style: 'margin-top:14px' },
      h('h3', { class: 'subhead', text: '网口链路' }),
      rows.length ? h('div', { class: 'table-wrap' }, h('table', { class: 'data' }, head, h('tbody', {}, rows)))
        : h('p', { class: 'muted', text: `测试期间 ${Object.keys(ports).join('、') || '各网口'} 的链路没有变化。` + (L.overrun ? '（链路记录有丢失）' : '') }));
  }

  function casesCard() {
    const st = { complete: ['good', '完成'], interrupted: ['warning', '中断'], failed: ['critical', '失败'], skipped: ['neutral', '跳过'] };
    const rows = D.cases.map((c) => {
      const down = Object.entries(c.link_down || {}).map(([n, s]) => `${n} 测量期间断开 ${s.toFixed(1)} 秒`);
      const note = [c.error, ...down, c.boosted ? `${c.timer_thread || 'ksoftirqd'} 已提升 ${c.boosted} 个` : '', c.deep_blocked ? '已阻止深度睡眠' : ''].filter(Boolean).join('；');
      const [lvl, txt] = st[c.status] || ['neutral', c.status];
      return h('tr', {},
        h('td', { text: String(c.index) }), h('td', { text: sLabel(c.scenario) }), h('td', { text: bLabel(c.backend) }),
        h('td', { text: String(c.period) }), h('td', { text: String(c.repeat) }), h('td', {}, badge(lvl, txt)),
        h('td', { class: 'num muted', text: num(c.warmup_max_nd ?? c.warmup_max) }),
        h('td', { class: 'muted', text: note }));
    });
    const head = h('thead', {}, h('tr', {}, ['#', '工况', '测量路径', '周期 µs', '轮次', '状态', '预热期最大 µs', '备注'].map((t, i) => h('th', { class: i === 6 ? 'num' : '', text: t }))));
    const table = h('table', { class: 'data' }, head, h('tbody', {}, rows));
    const tally = {};
    for (const c of D.cases) tally[c.status] = (tally[c.status] || 0) + 1;
    const summary = Object.entries(tally).map(([k, n]) => `${(st[k] || ['', k])[1]} ${n}`).join('，');
    return h('section', { class: 'card', 'aria-labelledby': 'h-cases' },
      h('header', {}, h('div', {}, h('h2', { id: 'h-cases', text: `全部工况（${D.cases.length}）` }), h('p', { text: summary }))),
      h('details', { class: 'fold', open: D.cases.some((c) => c.status !== 'complete' || Object.keys(c.link_down || {}).length) ? true : null },
        h('summary', { text: '展开工况列表' }), h('div', { class: 'table-wrap' }, table), linksBlock()));
  }

  // ------------------------------------------------------------------ assemble
  function rerender() {
    const y = window.scrollY;
    while (charts.length) charts.pop().destroy();
    clear(root);
    if (window.Chart) {
      const p = pal();
      Chart.defaults.font.family = cssVar('--font');
      Chart.defaults.color = p.ink2;
    }
    root.append(header(), kpis(), findingsCard(), filters(),
      overviewCard(), vsBaselineCard(), ladderCard(), deepCard(), pathsCard(), timelineCard(), perCpuCard(), outlierCard(), loadsCard(), envCard(), casesCard(),
      h('p', { class: 'page-foot', text: `RK1 实时性测试台 · 报告数据结构 v${D.schema} · ${D.meta.run_id}` }));
    window.scrollTo(0, y);
  }
  onSchemeChange(() => rerender());
  rerender();
})();
