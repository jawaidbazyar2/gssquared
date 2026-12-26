"use strict";
(() => {
const $ = id => document.getElementById(id);
const esc = value => String(value ?? "").replace(/[&<>"']/g, c => "&#" + c.charCodeAt(0) + ";");
const pct = (n, d) => d ? +(n * 100 / d).toFixed(1) + "%" : "Unscored";
const status = v => v === "PASS" ? "good" : v === "FAIL" ? "bad" : "warn";
const badge = v => `<span class="tag ${status(v)}">${esc(v)}</span>`;
const empty = text => `<div class="empty">${esc(text)}</div>`;
const group = (items, key) => {
  const map = new Map();
  for (const item of items) {
    const k = key(item);
    if (!map.has(k)) map.set(k, []);
    map.get(k).push(item);
  }
  return map;
};
const option = (key, label, value) => `<option value="${esc(key)}" ${key === value ? "selected" : ""}>${esc(label)}</option>`;
const field = (id, label, values, current) => `<label>${label}<select id="${id}">${values.map(([k,v]) => option(k,v,current)).join("")}</select></label>`;
const pair = r => r.id + "/" + r.machine;
const stamp = r => r.historical || r.utc.slice(0,16).replace("T"," ") + " UTC";
const dateLabel = r => r.historical ? r.historical.replace(/^(\d{4})(\d{2})(\d{2}).*/, "$1-$2-$3") : r.utc.slice(0,10);
const info = r => stamp(r) + " · " + r.run.slice(0,8);
const titles = {overview:"Test scoreboard", checks:"Individual checks", history:"Test history", evidence:"Screen evidence",demos:"Demo gallery",compare:"Compare screenshots"};
const deltaNames = {regressions:"Regression", fixes:"Improvement", added:"Added", removed:"Removed",
  changed_expectation:"Expectation changed", lost_coverage:"Lost coverage", restored_coverage:"Restored coverage"};
let picked, data, rows, runs, series, page, run, compare, current, focus, chartPoints;
let subsystem = "", machine = "", verdict = "", query = "", sort = "verdict", descending = false;
const diff = r => r.comparisons[compare];
const changes = (r, id) => Object.keys(deltaNames).filter(k => diff(r)[k]?.includes(id)).map(k => deltaNames[k]);
const flat = list => list.flatMap(r => r.checks.map(c => ({r,c})));
const totals = list => {
  const count = key => list.reduce((n,r) => n + r.summary[key],0);
  const pass = count("passed"), fail = count("failed"), open = count("unresolved");
  return {pass,fail,open,total:pass+fail+open,rate:pct(pass,pass+fail)};
};
function init(d) {
  if (d.schema !== 1) throw Error("Unsupported snapshot");
  data = d;
  rows = d.cases;
  rows.forEach((r,i) => { r.index=i; r.byId=new Map(r.checks.map(c => [c.id,c])); });
  runs = group(rows,r => r.run);
  series = group(rows,pair);
  if (!runs.has(run)) run = run === "" ? "" : data.run || "";
  if (!rows[0].comparisons[compare]) compare = data.comparison;
  if (!series.has(focus)) focus = [...series.keys()].sort((a,b) => series.get(b).length-series.get(a).length)[0];
  if (data.scope==="public") {
    const brand=document.querySelector(".brand");
    brand.href="/";
    brand.setAttribute("aria-label","GSSquared home");
    $("compare").parentElement.hidden=true;
  }
  $("stamp").textContent = (data.scope==="public" ? "Published history" : data.watch ? "Watching" : "Local") + " · " + runs.size + (runs.size===1?" run":" runs");
  $("compare").innerHTML = Object.keys(rows[0].comparisons).map(k =>
    option(k,k === "previous" ? "Previous equivalent" : k.slice(9),compare)).join("");
  $("run").innerHTML = (data.scope==="public" ? "" : option("","Latest per test",run)) + [...runs].reverse().map(([k,list]) => option(k,info(list[0]),run)).join("");
  render();
}
function render() {
  page = Object.hasOwn(titles,location.hash.slice(1)) ? location.hash.slice(1) : "overview";
  current = run ? runs.get(run) : data.latest.map(i => rows[i]);
  $("run").value = run;
  $("scope").hidden = ["history","evidence","compare"].includes(page);
  $("title").textContent = titles[page];
  const n = new Set(current.map(r => r.run)).size;
  $("context").textContent = page === "history" ? "Original attempts in chronological order. Select a cell to inspect its measurement."
    : page === "compare" ? "Compare rendered pixels at their original resolution. Visual differences are separate from test verdicts."
    : page === "evidence" ? "Guest frames from all recorded runs, newest first."
    : (run ? info(current[0]) : n + (n === 1 ? " run" : " runs combined")) +
      " · " + current.length + (current.length===1?" test profile":" test profiles") +
      " · " + [...new Set(current.map(r => r.machine))].join(", ");
  if (data.scope==="public" && !$("scope").hidden) {
    const r=current[0];
    const state=r.dirty===true?" · modified":r.dirty===false?"":" · tree status unknown";
    $("context").textContent=(run===data.run?data.label:"Historical result")+" · "+stamp(r)+
      " · "+(r.revision||"unknown revision").slice(0,12)+state;
  }
  for (const a of document.querySelectorAll("nav a")) {
    if (a.hash === "#"+(page==="demos"?"evidence":page)) a.setAttribute("aria-current","page");
    else a.removeAttribute("aria-current");
  }
  ({overview, checks, history:historyView, evidence, demos, compare:()=>visualCompare(rows, picked, compare, current)})[page]();
}
function go(to) {
  if (location.hash === "#"+to) render();
  else location.hash = to;
  window.scrollTo(0,0);
}
function chart(points, label) {
  chartPoints = points;
  const max = Math.max(1,...points.map(p=>p.value));
  const x = i => 42 + (points.length===1 ? 200 : i*400/(points.length-1));
  const y = v => 128-110*v/max;
  const path = points.map((p,i)=>x(i)+","+y(p.value)).join(" ");
  const first = points[0].r, last = points.at(-1).r;
  return `<svg class="chart" viewBox="0 0 456 158" role="group" aria-label="${label}">
    ${[...new Set([0,Math.round(max/2),max])].map(v=>`<line x1="42" x2="442" y1="${y(v)}" y2="${y(v)}"/><text x="34" y="${y(v)+4}" text-anchor="end">${v}</text>`).join("")}
    <polygon points="${x(0)},128 ${path} ${x(points.length-1)},128" fill="#e0f1f6"/>
    <polyline points="${path}" stroke="#007aa4" stroke-width="2.5" fill="none"/>
    ${points.map((p,i)=>`<circle data-point="${i}" tabindex="0" role="button" aria-label="${esc(p.caption)}" cx="${x(i)}" cy="${y(p.value)}" r="4.5"><title>${esc(p.caption)}</title></circle>`).join("")}
    <text x="42" y="151">${esc(dateLabel(first))}</text>
    <text x="442" y="151" text-anchor="end">${esc(dateLabel(last))}</text></svg>
    <div class="chart-caption" id="caption">${esc(points.at(-1).caption)}</div>`;
}
function reliability() {
  if (!data.attempts) return "";
  const sections=[];
  const selected=new Set(current.map(r=>r.run));
  const batches=new Set();
  for (const key of selected) {
    const attempt=data.attempts[key];
    if (attempt.batch) batches.add(attempt.batch);
    const gate=attempt.release;
    if (gate) {
      const verdict=["PASS","FAIL","INCOMPLETE"][gate.exit_code];
      sections.push(`<div><h3>Release check ${badge(verdict)}</h3>
        <p>Run ${esc(key.slice(0,8))} against ${esc(attempt.baseline_id.slice(0,8))} · ${gate.known_failures.length} known failures</p>
        <p class="mono">GSSquared SHA-256 ${esc(gate.executable_sha256)}</p>
        ${[...gate.errors,...gate.failures].map(m=>`<p>${esc(m)}</p>`).join("")}</div>`);
    }
  }
  for(const batch of batches){
    const members=[...runs].filter(([id])=>data.attempts[id].batch===batch);
    const complete=members.filter(([,list])=>list.every(r=>r.complete));
    const scored=members.some(([,list])=>totals(list).total);
    const passed=complete.filter(([,list])=>!totals(list).fail);
    const n=data.attempts[members[0][0]].repetitions;
    sections.push(`<div><h3>Repeated runs · ${passed.length} of ${n} ${scored?"passed":"captured"}</h3>
      <p>${complete.length} completed · ${members.length} recorded · ${esc(batch)}</p>
      <div class="tags">${members.map(([key,list])=>`<button data-run="${key}">Attempt ${data.attempts[key].iteration}
      ${badge(!list.every(r=>r.complete)?"INCOMPLETE":totals(list).fail?"FAIL":scored?"PASS":"CAPTURED")}</button>`).join("")}</div></div>`);
  }
  return sections.length?`<div class="panel stack notes">${sections.join("")}</div>`:"";
}
function programResults(){
  const dialog=$("detail");
  const result=r=>!r.complete?"INCOMPLETE":r.summary.failed?"FAIL":"PASS";
  const order={FAIL:0,INCOMPLETE:1,PASS:2};
  const programs=current.filter(r=>r.checks.length).sort((a,b)=>
    order[result(a)]-order[result(b)] || a.title.localeCompare(b.title) || a.machine.localeCompare(b.machine));
  const complete=programs.filter(r=>r.complete);
  const passed=complete.filter(r=>!r.summary.failed).length;
  dialog.querySelector("div").innerHTML=`
    <h2>Program results</h2>
    <p>${passed} of ${complete.length} evaluated · ${programs.length-complete.length} incomplete</p>
    <p>Each program counts once per machine. All its checks must pass. Incomplete runs and informational captures are excluded from the rate. Select a program to see its check history.</p>
    <table class="programs"><thead><tr><th>Program and machine</th><th class="num">Checks passed</th><th class="num">Result</th></tr></thead>
    <tbody>${programs.map(r=>`<tr><td><button data-series="${esc(pair(r))}">${esc(r.title)}</button>
      <br>${esc(r.machine)}<br><small>${esc(r.id)} · ${esc(r.subsystem)}</small></td>
      <td class="num">${r.summary.passed} / ${r.summary.planned}</td><td class="num">${badge(result(r))}</td></tr>`).join("")}</tbody></table>`;
  dialog.showModal();
  dialog.scrollTop=0;
}
function overview() {
  const scored=current.filter(r=>!r.capture_only);
  const captures=current.filter(r=>r.capture_only);
  const t=totals(scored);
  const evaluated=scored.filter(r=>r.complete);
  const passed=evaluated.filter(r=>!r.summary.failed).length;
  const sum = key => current.reduce((n,r)=>n+(diff(r)[key]?.length||0),0);
  const compared=scored.filter(r=>diff(r).status==="compared").length;
  const unstable=current.reduce((n,r)=>n+Object.keys(r.unstable).length,0);
  const metric=(label,value,sub,cls="")=>`<div><div class="label">${label}</div><div class="value ${cls}">${value}</div><small>${sub}</small></div>`;
  const systems=[...group(scored,r=>r.subsystem)].map(([name,list])=>({name,...totals(list)}))
    .sort((a,b)=>b.fail-a.fail || b.open-a.open || b.total-a.total);
  const seen=new Set(), points=[];
  for (const list of runs.values()) {
    for (const r of list) for (const c of r.checks) seen.add(pair(r)+"/"+c.id);
    points.push({r:list[0],value:seen.size,caption:info(list[0])+" · "+seen.size+" distinct checks"});
    if (list[0].run===run) break;
  }
  const issues=flat(current).filter(({r,c})=>c.verdict!=="PASS" || r.unstable[c.id]);
  const notes = current.flatMap(r=>{
    const d=diff(r);
    const messages=[];
    if (r.error) messages.push(r.error);
    if (d.status==="incompatible") messages.push("Incompatible "+d.fields.join(", "));
    if (d.status==="no_match") messages.push("No matching attempt");
    if (d.removed?.length) messages.push("Removed "+d.removed.join(", "));
    const outstanding=r.failures.filter(id=>r.unresolved[id]);
    if (outstanding.length) messages.push("Earlier failure still unresolved for "+outstanding.join(", "));
    return messages.map(message=>`<p><strong>${esc(r.title+" · "+r.machine)}</strong> — ${esc(message)}</p>`);
  });
  $("body").innerHTML=`
    ${current.some(r=>!r.complete)?'<div class="notice">Incomplete results. Some attempts did not finish or lack required evidence.</div>':""}
    ${data.scope==="public"?'<p class="explain">These success rates describe the tests run on this build. They do not measure overall Apple II hardware accuracy. <a href="snapshot.json">Download results</a></p>':""}
    ${captures.length?`<details class="panel notes" ${scored.length?"":"open"}>
      <summary>Informational screens · ${captures.filter(r=>r.complete).length} of ${captures.length} captured</summary>
      <p>These observations have no pass or fail criteria and are excluded from check and program success rates.</p>
      ${images(captures)}</details>`:""}
    <div class="panel metrics" ${scored.length?"":'style="display:none"'}>
      ${metric("Test success rate",t.rate,t.pass+" of "+(t.pass+t.fail)+" evaluated passed","good")}
      <button id="programs" aria-haspopup="dialog" aria-controls="detail">
        <span class="label">Test programs passing ↗</span>
        <span class="value">${pct(passed,evaluated.length)}</span>
        <small>${passed} of ${evaluated.length} evaluated</small>
      </button>
      ${metric("Execution coverage",pct(t.pass+t.fail,t.total),t.open+" unresolved of "+t.total)}
      ${metric("Failed checks",t.fail,unstable+" unstable",t.fail?"bad":"")}
      ${metric("Regressions",compared?sum("regressions"):"—",sum("fixes")+" improvements",sum("regressions")?"bad":"")}
    </div>
    <div class="grid" ${scored.length?"":'style="display:none"'}><section class="panel">
      <div class="head"><h2>Subsystems</h2><div class="legend"><span><i class="dot PASS"></i>Passed</span><span><i class="dot FAIL"></i>Failed</span><span><i class="dot open"></i>Unresolved</span></div></div>
      <table class="sys"><thead><tr><th>Subsystem</th><th>Results</th><th class="num">Passed / planned</th><th class="num">Success</th></tr></thead>
      <tbody>${systems.map(s=>`<tr><td><button data-system="${esc(s.name)}">${esc(s.name)}</button></td>
      <td><div class="strip" title="${s.fail} failed, ${s.open} unresolved">${[s.pass,s.fail,s.open].map((v,i)=>`<i class="${["PASS","FAIL","open"][i]}" style="width:${100*v/s.total}%"></i>`).join("")}</div></td>
      <td class="num">${s.pass} / ${s.total}</td><td class="num ${s.fail?"bad":s.open?"warn":"good"}">${s.rate}</td></tr>`).join("")}</tbody></table>
      <p>Compared ${compared} of ${scored.length} scored profiles · ${sum("lost_coverage")} lost observations · ${sum("added")} added · ${sum("removed")} removed</p>
    </section><div class="stack">
      <section class="panel"><div class="head"><h2>Growth in checks</h2><button data-show="history">History ↗</button></div>
      <p>Cumulative unique checks by machine across recorded runs</p>
      ${chart(points,"Cumulative check count")}</section>
      <section class="panel"><div class="head"><h2>Needs attention</h2><button data-filter="Attention">View all (${issues.length}) →</button></div>
      ${issues.length?`<table><tbody>${issues.slice(0,6).map(({r,c})=>`<tr><td><button data-case="${r.index}" data-check="${esc(c.id)}">${esc(c.description)}</button><br><small>${esc(r.title)} · ${esc(r.machine)}</small></td><td class="num">${badge(r.unstable[c.id]?"UNSTABLE":c.verdict)}</td></tr>`).join("")}</tbody></table>`:empty("No failing, unresolved or unstable checks.")}</section>
    </div></div>
    ${reliability()}
    ${notes.length?`<details class="panel notes"><summary>Comparison notes (${notes.length})</summary>${notes.join("")}</details>`:""}`;
}
const pick=(list,key,label)=>[["",label],...[...new Set(list.map(r=>r[key]))].sort().map(x=>[x,x])];
const searchBox=()=>`<label>Find a check<input type="search" placeholder="Name or ID" id="search" value="${esc(query)}"></label>`;
const searchMatch=(r,c)=>[c.id,c.description,r.title,r.id].join(" ").toLowerCase().includes(query.toLowerCase());
function checks(){
  const systems=pick(current,"subsystem","All subsystems"), machines=pick(current,"machine","All machines");
  if (!systems.some(([s])=>subsystem===s)) subsystem="";
  if (!machines.some(([m])=>machine===m)) machine="";
  $("body").innerHTML=`<div class="controls filters">${searchBox()}${field("system","Subsystem",systems,subsystem)}
    ${field("machine","Machine",machines,machine)}
    ${field("verdict","Results",[["","All checks"],...["Attention","Failed","Unresolved","Unstable","Changed","Regression","Improvement","Passed"].map(v=>[v,v])],verdict)}
    <button id="reset">Clear filters</button></div><div class="panel" id="table"></div>`;
  $("search").oninput=e=>{query=e.target.value;checkTable()};
  $("system").onchange=e=>{subsystem=e.target.value;checkTable()};
  $("machine").onchange=e=>{machine=e.target.value;checkTable()};
  $("verdict").onchange=e=>{verdict=e.target.value;checkTable()};
  $("reset").onclick=()=>{subsystem=machine=verdict=query="";checks()};
  checkTable();
}
const showValue = v => v == null ? "—" : Array.isArray(v) ? (v[0]===v[1]?v[0]:v.join(" – ")) : String(v);
const expected=c=>showValue(c.expected??c.range);
const tableValue = value => /^[0-9a-f]{64}$/i.test(value)
  ? `<span class="mono" title="${esc(value)}">${value.slice(0,12)}…</span>`
  : esc(value);
function checkTable(){
  const list=flat(current).filter(({r,c})=>{
    if ((subsystem && subsystem!==r.subsystem)||(machine && r.machine!==machine)||!searchMatch(r,c)) return false;
    const v=c.verdict;
    switch(verdict){
      case "Attention":return v!=="PASS"||r.unstable[c.id];
      case "Failed":return v==="FAIL";
      case "Passed":return v==="PASS";
      case "Unresolved":return !["PASS","FAIL"].includes(v);
      case "Unstable":return r.unstable[c.id];
      case "Changed":return changes(r,c.id).length;
      case "":return true;
      default:return changes(r,c.id).includes(verdict);
    }
  });
  const val=({r,c})=>sort==="machine"?r.machine:sort==="title"?r.title:c[sort];
  list.sort((a,b)=>String(val(a)).localeCompare(String(val(b)),undefined,{numeric:true})*(descending?-1:1));
  const col=(key,name)=>`<th><button data-sort="${key}">${name} ${sort===key?descending?"↓":"↑":"↕"}</button></th>`;
  $("table").innerHTML=`<div class="head"><h2>${list.length} checks</h2><button data-show="history">History ↗</button></div>
    ${list.length?`<div class="scroll"><table><thead><tr>${col("description","Check")}${col("title","Test")}${col("machine","Machine")}
    <th>Expected</th><th>Observed</th>${col("verdict","Result")}<th>Change</th></tr></thead><tbody>
    ${list.map(({r,c})=>`<tr><td><button data-case="${r.index}" data-check="${esc(c.id)}">${esc(c.description)}</button><br><span class="mono muted">${esc(c.id)}</span></td>
    <td>${esc(r.title)}</td><td>${esc(r.machine)}</td><td>${tableValue(expected(c))}</td><td>${tableValue(showValue(c.actual))}</td>
    <td>${badge(c.verdict)} ${r.unstable[c.id]?badge("UNSTABLE"):""}</td><td>${changes(r,c.id).join(", ")||(diff(r).status==="compared"?"—":"No comparison")}</td></tr>`).join("")}</tbody></table></div>`:empty("No checks match these filters.")}`;
}
function historyView(){
  const list=series.get(focus), last=list.at(-1);
  const options=[...series].map(([k,a])=>[k,a[0].title+" · "+a[0].machine]).sort((a,b)=>a[1].localeCompare(b[1]));
  if(last.capture_only){
    $("body").innerHTML=`<div class="controls filters">${field("series","Test and machine",options,focus)}</div>
      <h2>Informational screens</h2><p>${list.filter(r=>r.complete).length} of ${list.length} captured · unscored</p>
      ${images([...list].reverse())}`;
    $("series").onchange=e=>{focus=e.target.value;query="";historyView()};
    return;
  }
  $("body").innerHTML=`<div class="controls filters">${field("series","Test and machine",options,focus)}${searchBox()}</div>
    <div class="stack"><section class="panel"><div class="head"><h2>Passing checks over time</h2><small>${list.length} ${list.length===1?"attempt":"attempts"} · latest ${last.summary.passed} / ${last.summary.planned} passed</small></div>
    <div style="max-width:650px;margin:auto">${chart(list.map((r,i)=>({r,value:r.summary.passed,caption:"#"+(i+1)+" · "+info(r)+" · "+r.summary.passed+"/"+r.summary.planned+" passed"})),"Passing checks by attempt")}</div>
    <p>Counts include all versions and configurations. Changes are scored only for compatible attempts.</p></section>
    <section class="panel"><div class="head"><h2>Check history</h2><div class="legend">✓ Passed　× Failed　? Unresolved　– Absent</div></div><div id="matrix"></div></section></div>`;
  $("series").onchange=e=>{focus=e.target.value;query="";historyView()};
  $("search").oninput=e=>{query=e.target.value;matrix(list)};
  matrix(list);
}
function matrix(list){
  const all=new Map();
  for(const r of list) for(const c of r.checks) all.set(c.id,c);
  const ids=[...all].filter(([,c])=>searchMatch(list.at(-1),c));
  $("matrix").innerHTML=ids.length?`<div class="scroll"><table class="heat"><thead><tr><th>Check / attempt</th>
    ${list.map((r,i)=>`<th><button data-run="${r.run}" title="${esc(info(r))}">#${i+1}</button></th>`).join("")}</tr></thead>
    <tbody>${ids.map(([id,c])=>`<tr><td><button title="${esc(c.description)}" data-check="${esc(id)}" data-case="${list.findLast(r=>r.byId.has(id)).index}">${esc(id.slice(list[0].id.length+1))}</button></td>
    ${list.map(r=>{
      const v=r.byId.get(id)?.verdict;
      const label=esc(c.description+" · "+info(r)+" · "+v);
      return v?`<td><button class="cell ${v==="PASS"||v==="FAIL"?v:"open"}" title="${label}" aria-label="${label}" data-case="${r.index}" data-check="${esc(id)}">${v==="PASS"?"✓":v==="FAIL"?"×":"?"}</button></td>`:"<td>–</td>";
    }).join("")}</tr>`).join("")}</tbody></table></div>`:empty("No matching checks.");
}
function syncTable(r){
  const frames=r.screenshots.filter(s=>s.timing);
  const varied=frames.filter(s=>s.timing.positions>1 || s.timing.spread>0);
  const tables=[...group(frames,s=>s.timing.hz)].map(([hz,list])=>{
    const methods=[...new Set(list.map(s=>s.timing.method))];
    const pattern=s=>s.name==="result"?"HGR return":s.timing.mode+(s.timing.phase?" "+(s.timing.phase>0?"+":"")+s.timing.phase:"");
    const lines=[...group(list,pattern)].map(([mode,shots])=>{
      const cells=methods.map(method=>{
        const shot=shots.find(s=>s.timing.method===method);
        if(!shot) return "<td>—</td>";
        const t=shot.timing;
        return `<td><button data-case="${r.index}" data-shot="${r.screenshots.indexOf(shot)}">${esc(t.h[0])}, ${esc(t.v[0])}${varied.includes(shot)?" *":""}</button></td>`;
      });
      return `<tr><td>${esc(mode)}</td>${cells.join("")}</tr>`;
    });
    return `<div class="scroll"><table><thead><tr><th>${esc(hz)} Hz</th>${methods.map(m=>`<th>${esc(m)}</th>`).join("")}</tr></thead>
      <tbody>${lines.join("")}</tbody></table></div>`;
  });
  return `<details class="panel notes sync"><summary>VIDSYNC · ${esc(r.machine)} · ${frames.length} captures · ${varied.length} with variation</summary>
    <p>${esc(info(r))} · Unscored. Select a horizontal, vertical position to see the screenshot and all nine samples.
    An asterisk marks a change in position or frame interval. HGR +1 and −1 shift the phase by one cycle. HGR return repeats the initial setting after the sweep.</p>
    ${tables.join("")}</details>`;
}
function timingDetails(t){
  const label=t.method ? [t.mode,t.method,t.hz+" Hz","phase "+t.phase] :
    [t.name, ...(t.lang==null?[]:["language "+t.lang,"primary "+t.primary]), ...(t.hz?[t.hz+" Hz"]:[])];
  const intervals=t.intervals;
  return `<h3>${esc(label.join(" · "))}</h3>
    <p>PC $${esc(t.address.toString(16))} · distinct raster positions ${esc(t.positions)} · interval spread ${esc(t.spread)} ticks</p>
    <div class="scroll"><table><thead><tr><th>Frame</th><th>H</th><th>V</th><th>14 MHz ticks</th><th>Interval</th></tr></thead>
    <tbody>${t.c14m.map((clock,i)=>`<tr><td>${i+1}</td><td>${esc(t.h[i])}</td><td>${esc(t.v[i])}</td><td>${esc(clock)}</td><td>${esc(intervals[i-1]??"—")}</td></tr>`).join("")}</tbody></table></div>`;
}
function images(list){
  const tables=list.filter(r=>r.screenshots.some(s=>s.timing)).map(syncTable).join("");
  const cards=list.flatMap(r=>r.screenshots.map((s,i)=>s.timing?"":`<button class="panel" data-case="${r.index}" data-shot="${i}">
    ${s.path?`<img loading="lazy" src="${esc(s.path)}" alt="${esc(r.title+" "+s.name)}">`:esc(s.error)}
    <strong>${esc(r.title)} · ${r.capture_only&&r.complete?"Unscored · "+esc(s.name):esc(s.name)}</strong><br>${esc(r.machine)}<br><small>${esc(info(r))}</small></button>`));
  const gallery=cards.join("");
  return tables+(gallery?`<div class="gallery">${gallery}</div>`:"") || empty("No screenshot was recorded.");
}
const demoIds=["textfunk","crazy-cycles","crazy-cycles-2","xmas-demo"];
function demos(){
  const list=current.filter(r=>demoIds.includes(r.id)).sort((a,b)=>
    demoIds.indexOf(a.id)-demoIds.indexOf(b.id) || a.platform-b.platform);
  $("body").innerHTML=`<div class="controls filters"><a href="#evidence">← All evidence</a>
    ${field("demo-test","Program",pick(list,"title","All programs"),"")}
    ${field("demo-machine","Machine",pick(list,"machine","All machines"),"")}</div>
    <p>Unscored · These are timed captures. Animation timing and host load can change pixels.
    Select a screenshot for details or its comparison for the full difference view.</p>
    <strong id="demo-summary" aria-live="polite"></strong><div id="demo-frames"></div>`;
  function draw(){
    const t=$("demo-test").value,m=$("demo-machine").value;
    const selected=list.filter(r=>(!t||r.title===t)&&(!m||r.machine===m));
    const frames=$("demo-frames"),summary=$("demo-summary");
    $("context").textContent=selected.length+" demo profiles · Native resolution · Zero channel tolerance";
    summary.textContent="";
    frames.innerHTML=selected.map(r=>{
      const reference=diff(r).status==="compared" ? diff(r).run.slice(0,8) : "";
      const cards=r.screenshots.map((s,i)=>{
        const label={"at-8s":"8 s","at-24s":"24 s",result:"48 s"}[s.name] || s.name;
        return `<article class="panel"><button data-case="${r.index}" data-shot="${i}">
          ${s.path?`<img src="${esc(s.path)}" loading="lazy" alt="${esc(r.title+" "+r.machine+" "+label)}">`:esc(s.error)}
          <strong>${esc(label)}</strong> · Details</button>
          ${s.path?`<button data-visual="${r.index}/${i}">Checking…</button>`:""}</article>`;
      }).join("");
      return `<section class="notes"><h2>${esc(r.title)} · ${esc(r.machine)}</h2>
        <p>${esc(info(r))}${reference?" · Reference "+esc(reference):""}${r.complete?"":" · Incomplete"}</p>
        ${r.milestone?`<p>${esc(r.milestone)}</p>`:""}
        ${cards?`<div class="gallery demos">${cards}</div>`:empty("No frames recorded.")}</section>`;
    }).join("") || empty("No matching demos. Choose Latest per test or another machine.");
    compareGallery(frames.querySelectorAll("[data-visual]"),summary);
  }
  $("demo-test").onchange=$("demo-machine").onchange=draw;
  draw();
}
async function compareGallery(buttons,summary){
  if (!buttons.length) return;
  let same=0,changed=0,missing=0;
  summary.textContent="Checking "+buttons.length+" captures…";
  for(const button of buttons){
    if (!button.isConnected) return;
    const [index,i]=button.dataset.visual.split("/");
    const r=rows[index],s=r.screenshots[i],ref=matchedFrame(rows,r,s,compare);
    if (!ref){
      button.textContent="No matching frame · Choose reference →";
      missing++;
      continue;
    }
    try{
      const result=await exactDifference(ref,s);
      if(result.changed){
        changed++;
        button.textContent=result.changed.toLocaleString()+" pixels differ →";
      } else {
        same++;
        button.textContent="Identical pixels →";
      }
    } catch(e){
      missing++;
      button.textContent=e.message+" · Inspect →";
    }
  }
  if(buttons[0].isConnected)
    summary.textContent=same+" identical · "+changed+" changed · "+missing+" without comparison";
}
function evidence(){
  const list=rows.filter(r=>r.screenshots.length).reverse();
  $("body").innerHTML=`<div class="controls filters">
    ${rows.some(r=>demoIds.includes(r.id))?'<a href="#demos">Demo gallery · Compare timed frames →</a>':""}
    ${field("image-test","Test",pick(list,"title","All tests"),"")}${field("image-machine","Machine",pick(list,"machine","All machines"),"")}</div><div id="gallery"></div>`;
  function draw(){
    const t=$("image-test").value,m=$("image-machine").value;
    $("gallery").innerHTML=images(list.filter(r=>(!t||r.title===t)&&(!m||r.machine===m)));
  }
  $("image-test").onchange=$("image-machine").onchange=draw;
  draw();
}
function detail(r,id,shot){
  const dialog=$("detail"), c=r.byId.get(id), s=r.screenshots[shot];
  const item=(key,value)=>`<dt>${key}</dt><dd>${esc(value)}</dd>`;
  const fields=c?`${badge(c.verdict)} <span class="mono">${esc(c.id)}</span><dl>
    ${item("Expected",expected(c))}${item("Observed",showValue(c.actual))}
    ${c.units?item("Units",c.units):""}${c.reason?item("Reason",c.reason):""}
    ${item("Subsystem",r.subsystem)}${item("Provenance",data.provenance[c.provenance])}${item("Source",c.source)}
    ${r.credit?item("Credit",r.credit):""}
    ${item("Comparison",changes(r,id).join(", ")|| (diff(r).status==="compared"?"Unchanged":diff(r).status.replace("_"," ")))}
    ${diff(r).run?item("Compared to",diff(r).run):""}
    ${r.unstable[id]?item("Unstable",Object.entries(r.unstable[id]).map(([k,v])=>k+" × "+v).join(", ")):""}
    </dl>
    ${c.mismatches?.length?`<h3>Cycle mismatches</h3><pre style="overflow:auto">${esc(c.mismatches.join("\n"))}</pre>`:""}`:"";
  dialog.querySelector("div").innerHTML=`<h2>${esc(c?.description||s?.name)}</h2><p>${esc(r.title+" · "+r.machine+" · "+stamp(r))}</p>
    ${fields}${s?s.path?`<a href="${esc(s.path)}" target="_blank" rel="noopener"><img src="${esc(s.path)}" alt="Open full PNG"></a><small>${s.width} × ${s.height} · SHA-256 ${esc(s.sha256)}</small>`:esc(s.error):images([r])}
    ${s?.path?`<button data-visual="${r.index}/${shot}">Compare this screenshot →</button>`:""}
    ${r.milestone?`<p>Manual review · ${esc(r.milestone)}</p>`:""}
    ${s?.timing||s?.frame?timingDetails(s.timing||s.frame):""}
    ${r.screen?`<details><summary>Captured text · ${r.screen[0].length} columns</summary>
      <p>Use the PNG to inspect inverse and flashing characters. The run record preserves the raw text bytes.</p>
      <pre style="overflow:auto">${esc(r.screen.join("\n"))}</pre></details>`:""}
    <h3>Run details</h3><dl>${item("Run ID",r.run)}${item("Revision",(r.revision||"Unknown")+(r.dirty===true?" · modified":r.dirty===false?" · clean":" · working tree unknown"))}
    ${item("Suite",r.suite)}${item("Versions","Test "+r.version+" · scoring "+r.scoring)}${r.error?item("Error",r.error):""}</dl>
    <button data-series="${esc(pair(r))}">View test history →</button>
    <h3>Run with the current checkout</h3><code>python3 tests/run.py ${esc(r.id)}${r.platform==null?"":" --platform "+Number(r.platform)}</code>`;
  if(!dialog.open) dialog.showModal();
  dialog.scrollTop=0;
}
$("detail").querySelector(".close").onclick=()=>$("detail").close();
$("run").onchange=e=>{run=e.target.value;render()};
$("compare").onchange=e=>{compare=e.target.value;render()};
window.addEventListener("hashchange",()=>{query="";render()});
document.addEventListener("click",e=>{
  const target=e.target.closest("button,[data-point]");
  if(!target) return;
  const d=target.dataset;
  if(target.id==="programs") programResults();
  else if(d.visual){
    picked=d.visual;
    $("detail").close();
    go("compare");
  } else if(d.case!==undefined) detail(rows[d.case],d.check,d.shot);
  else if(d.sort){
    descending=sort===d.sort&&!descending;
    sort=d.sort;checkTable();
  } else if(d.system||d.filter){
    subsystem=d.system||"";verdict=d.filter||"";machine=query="";go("checks");
  } else if(d.point!==undefined||d.run){
    run=d.run||chartPoints[d.point].r.run;
    go("overview");
  } else if(d.series){
    $("detail").close();focus=d.series;query="";go("history");
  } else if(d.show) go(d.show);
});
for(const event of ["mouseover","focusin"]) document.addEventListener(event,e=>{
  if(e.target.dataset?.point!==undefined) $("caption").textContent=chartPoints[e.target.dataset.point].caption;
});
document.addEventListener("keydown",e=>{
  if(e.target.dataset?.point!==undefined&&["Enter"," "].includes(e.key)){
    e.preventDefault();e.target.dispatchEvent(new MouseEvent("click",{bubbles:true}));
  }
});
if (!window.GS2_DATA) return;
init(window.GS2_DATA);
if(data.watch) setInterval(()=>{
  if(document.hidden||$("detail").open||page==="compare") return;
  const script=document.createElement("script");
  script.src="data.js?"+Date.now();
  script.onload=()=>{
    script.remove();
    if(window.GS2_DATA.generated!==data.generated) init(window.GS2_DATA);
  };
  script.onerror=()=>script.remove();
  document.head.append(script);
},5000);
})();
