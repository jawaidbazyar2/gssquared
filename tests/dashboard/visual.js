"use strict";
// Compare decoded pixels in the same sRGB canvas space. Never resize the input.
function pixelDifference(left, right, tolerance, output) {
  if (left.length !== right.length || left.length % 4) throw Error("Mismatched pixel buffers");
  let changed = 0, maximum = 0;
  for (let i=0; i<left.length; i+=4) {
    let delta = 0;
    for(let ch=0;ch<4;ch++) delta=Math.max(delta,Math.abs(left[i+ch]-right[i+ch]));
    maximum = Math.max(maximum, delta);
    const differs = delta > tolerance;
    if (differs) changed++;
    output[i] = differs ? 255 : 17;
    output[i+1] = differs ? 92 : 24;
    output[i+2] = differs ? 32 : 34;
    output[i+3] = 255;
  }
  return {changed, maximum, pixels:left.length/4};
}

async function archivedImage(shot) {
  if (location.protocol !== "file:") return shot.path;
  if (!window.GS2_FRAMES?.[shot.sha256]) {
    await new Promise((resolve,reject)=>{
      const script=document.createElement("script");
      script.onload=()=>{script.remove();resolve()};
      script.onerror=()=>reject(Error("Could not load offline images"));
      script.src="frames.js";
      document.head.append(script);
    });
  }
  const png=window.GS2_FRAMES[shot.sha256];
  if (!png) throw Error("Offline image unavailable. Regenerate the dashboard.");
  return "data:image/png;base64,"+png;
}

async function decodeFrame(src) {
  const image=new Image();
  image.src=src;
  await image.decode();
  const canvas=document.createElement("canvas");
  canvas.width=image.naturalWidth;
  canvas.height=image.naturalHeight;
  const context=canvas.getContext("2d");
  context.drawImage(image,0,0);
  const pixels=context.getImageData(0,0,canvas.width,canvas.height);
  return {canvas, pixels, width:canvas.width, height:canvas.height};
}

// A name alone is insufficient. History determines profile equivalence.
function matchedFrame(rows, row, shot, comparison) {
  const diff=row.comparisons[comparison];
  if (!shot.path || diff?.status!=="compared") return;
  const ref=rows.find(r=>r.run===diff.run && r.id===row.id && r.platform===row.platform);
  return ref?.screenshots.find(s=>s.name===shot.name && s.path);
}

async function exactDifference(reference, current) {
  const a=await decodeFrame(await archivedImage(reference));
  const b=await decodeFrame(await archivedImage(current));
  if(a.width!==b.width||a.height!==b.height) throw Error("Dimensions changed");
  return pixelDifference(a.pixels.data,b.pixels.data,0,new Uint8ClampedArray(a.pixels.data.length));
}

function visualCompare(rows, picked, comparison, selection) {
  const $=id=>document.getElementById(id);
  const items=new Map();
  for (const row of [...rows].reverse()) row.screenshots.forEach((shot,index)=>{
    if (shot.path) items.set(row.index+"/"+index, {row,shot});
  });
  $("body").innerHTML=`<section class="panel">
    <div class="visual-controls">
    <label>Current frame<select id="candidate"></select></label>
    <label>Reference frame<select id="reference"></select></label>
    <label>Local hardware or reference PNG<input type="file" accept="image/png" id="hardware"></label>
    </div><p>A local file stays in this browser. Match the machine, video mode and capture timing before interpreting differences.</p>
    <div id="visual-output" aria-live="polite"></div></section>
    <section class="panel notes" id="sweep"><div class="head"><h2>Visual regression review</h2>
    <button id="scan">Check selected results</button></div>
    <p>Compare each captured frame in the Overview selection with its matching reference. Exact pixel changes need review and do not change test scores.</p>
    <div id="scan-results" aria-live="polite"></div></section>`;
  const current=$("candidate"), reference=$("reference"), file=$("hardware"), output=$("visual-output");
  const label=({row,shot})=>[row.run.slice(0,8),row.title,row.machine,shot.name].join(" · ");
  if (!items.size) {
    $("sweep").hidden=true;
    output.textContent="No archived images available.";
    return;
  }
  $("sweep").hidden=!selection.some(row=>row.screenshots.length && row.comparisons[comparison].status==="compared" &&
    rows.some(r=>r.run===row.comparisons[comparison].run && r.id===row.id && r.platform===row.platform && r.screenshots.length));
  for (const [key,item] of items) current.add(new Option(label(item),key));
  if (items.has(picked)) current.value=picked;
  else {
    const match=[...items].find(([,a])=>a.shot.name==="result" && a.row.id!=="debug-smoke");
    if (match) current.value=match[0];
  }
  let serial=0;
  function choose(){
    const {row,shot}=items.get(current.value);
    const matching=matchedFrame(rows,row,shot,comparison);
    reference.replaceChildren(new Option("Select a frame or local PNG",""));
    for (const [key,item] of items) {
      if (key===current.value) continue;
      const matched=item.shot===matching;
      reference.add(new Option((matched?"Matched · ":"")+label(item),key,false,matched));
    }
    // A first sweep has no matching prior run. Compare offsets and the
    // return capture with the same machine's initial phase-zero pattern.
    const timing=shot.timing;
    if (!reference.value && timing && (timing.phase || shot.name==="result")) {
      const zero=[...items].find(([,item])=>item.row===row && item.shot.name!=="result" &&
        item.shot.timing?.phase===0 && item.shot.timing.hz===timing.hz &&
        item.shot.timing.method===timing.method && item.shot.timing.mode===timing.mode);
      if (zero) reference.value=zero[0];
    }
    file.value="";
    draw();
  }
  async function draw(){
    const request=++serial;
    const selected=items.get(current.value), prior=items.get(reference.value), upload=file.files[0];
    output.textContent="Loading frames…";
    let url;
    try {
      const right=await decodeFrame(await archivedImage(selected.shot));
      if (request!==serial) return;
      if (!prior && !upload) {
        output.textContent="Choose a reference to compare with this frame.";
        return;
      }
      if (upload) {
        if (upload.type!=="image/png") throw Error("Choose a PNG reference.");
        url=URL.createObjectURL(upload);
      }
      const left=await decodeFrame(url || await archivedImage(prior.shot));
      if (request!==serial) return;
      if(left.width!==right.width || left.height!==right.height)
        throw Error(`Different dimensions · reference ${left.width} × ${left.height}, current ${right.width} × ${right.height}. No resampling applied.`);
      const matched=reference.selectedOptions[0].text.startsWith("Matched");
      output.innerHTML=`<h3 id="visual-score"></h3><p id="visual-note"></p>
        <div class="controls">
          <label>View<select id="mode"><option>Side by side</option><option>Wipe</option><option>Difference</option></select></label>
          <label>Zoom<select id="zoom"><option value="0">Fit</option><option value="1">1×</option><option value="2">2×</option><option value="4">4×</option><option value="8">8×</option></select></label>
          <label>Channel tolerance <span id="limit">0</span><input id="tolerance" type="range" min="0" max="255" value="0"></label>
          <label hidden>Wipe position<input id="wipe" type="range" min="0" max="100" value="50"></label>
        </div><div class="frames" id="frames"></div>
        <output class="mono" id="sample">Point at a pixel to inspect its coordinates and RGBA values.</output>`;
      $("visual-note").textContent=upload?"Local reference · "+upload.name:
        matched?"Equivalent run and capture point":"Manual comparison · check that both captures represent the same scene.";
      if (selected.row.id==="debug-smoke")
        $("visual-note").textContent+=" Debug smoke captures an unsynchronized startup frame.";
      showComparison(left,right);
    } catch(e) {
      if (request===serial) output.textContent=e.message;
    } finally {
      if(url) URL.revokeObjectURL(url);
    }
  }
  $("scan").onclick=async()=>{
    const button=$("scan"), results=$("scan-results");
    button.disabled=true;
    results.replaceChildren();
    let compared=0, changed=0, missing=0;
    const summary=document.createElement("h3");
    results.append(summary);
    for(const r of selection){
      if (!r.screenshots.length) continue;
      for(const [i,s] of r.screenshots.entries()){
        if (!results.isConnected) return;
        const match=matchedFrame(rows,r,s,comparison);
        const line=document.createElement("p");
        const label=r.title+" · "+r.machine+" · "+s.name;
        results.append(line);
        if(!match){
          line.textContent=label+" · no equivalent capture";
          missing++;
          continue;
        }
        try {
          const result=await exactDifference(match,s);
          compared++;
          if(result.changed) changed++;
          const link=document.createElement("button");
          link.textContent=label+" · "+result.changed.toLocaleString()+" differing pixels";
          link.onclick=()=>{current.value=r.index+"/"+i;choose();current.scrollIntoView({block:"center"})};
          line.append(link);
        } catch(e) {
          missing++;
          line.textContent=label+" · "+e.message;
        }
      }
    }
    summary.textContent=compared+" compared · "+changed+" changed · "+missing+" unmatched";
    button.disabled=false;
  };
  current.onchange=choose;
  reference.onchange=()=>{file.value="";draw()};
  file.onchange=()=>{reference.value="";draw()};
  choose();
}

function showComparison(left,right){
  const $=id=>document.getElementById(id);
  const {width,height}=right;
  const difference=document.createElement("canvas"), wipe=document.createElement("canvas");
  for (const c of [difference,wipe]) {c.width=width;c.height=height}
  const ctx=difference.getContext("2d"), bitmap=ctx.createImageData(width,height);
  function calculate(){
    const limit=Number($("tolerance").value);
    $("limit").textContent=limit;
    const {changed,pixels,maximum}=pixelDifference(left.pixels.data,right.pixels.data,limit,bitmap.data);
    ctx.putImageData(bitmap,0,0);
    $("visual-score").textContent=`${changed.toLocaleString()} of ${pixels.toLocaleString()} pixels differ (${(100*changed/pixels).toFixed(2)}%) · maximum channel change ${maximum}`;
  }
  function split(){
    const x=Math.round(width*Number($("wipe").value)/100);
    const g=wipe.getContext("2d");
    g.clearRect(0,0,width,height);
    if(x) g.drawImage(left.canvas,0,0,x,height,0,0,x,height);
    if(x<width) g.drawImage(right.canvas,x,0,width-x,height,x,0,width-x,height);
  }
  function view(){
    const mode=$("mode").value;
    $("wipe").parentElement.hidden=mode!=="Wipe";
    const panes=mode==="Side by side"?[["Reference",left.canvas],["Current",right.canvas],["Difference",difference]]:
      mode==="Wipe"?[["Reference / Current",wipe]]:[["Changed pixels in orange",difference]];
    $("frames").replaceChildren();
    const scrolls=[];
    for(const [title,canvas] of panes){
      const figure=document.createElement("figure");
      figure.innerHTML='<figcaption></figcaption><div class="pixels"></div>';
      figure.firstChild.textContent=title;
      const container=figure.lastChild;
      scrolls.push(container);
      container.onscroll=()=>{
        for(const other of scrolls) if(other!==container){
          other.scrollLeft=container.scrollLeft;
          other.scrollTop=container.scrollTop;
        }
      };
      canvas.style.width=Number($("zoom").value)?width*Number($("zoom").value)+"px":"100%";
      canvas.onpointermove=e=>{
        const box=canvas.getBoundingClientRect();
        const x=Math.floor((e.clientX-box.left)*width/box.width), y=Math.floor((e.clientY-box.top)*height/box.height);
        const i=4*(y*width+x);
        const rgba=frame=>frame.pixels.data.slice(i,i+4).join(", ");
        $("sample").textContent=`(${x}, ${y}) · Reference [${rgba(left)}] · Current [${rgba(right)}]`;
      };
      container.append(canvas);
      $("frames").append(figure);
    }
  }
  $("tolerance").oninput=calculate;
  $("wipe").oninput=split;
  $("mode").onchange=$("zoom").onchange=view;
  calculate();split();view();
}
