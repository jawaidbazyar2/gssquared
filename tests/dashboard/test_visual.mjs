import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { runInNewContext } from "node:vm";

const script = readFileSync(new URL("./visual.js", import.meta.url), "utf8");
const compare = runInNewContext(script + "\npixelDifference");
const left = Uint8Array.of(0, 128, 255, 255, 30, 30, 30, 254);
const right = Uint8Array.of(10, 122, 252, 255, 30, 30, 30, 255);
const output = new Uint8Array(left.length);

assert.equal(compare(left, left, 0, output).changed, 0);
assert.deepEqual({...compare(left, right, 0, output)}, {changed: 2, maximum: 10, pixels: 2});
assert.equal(compare(left, right, 1, output).changed, 1);
assert.notDeepEqual(output.slice(0, 4), output.slice(4));
assert.equal(compare(right, left, 10, output).changed, 0);
assert.throws(() => compare(left, right.slice(4), 0, output), /Mismatched/);
assert.throws(() => compare(left.slice(1), right.slice(1), 0, output), /Mismatched/);

const match = runInNewContext(script + "\nmatchedFrame");
const row = {id:"textfunk", platform:5, comparisons:{previous:{status:"compared",run:"old"}}};
const shot = {name:"at-8s",path:"current.png"};
const previous = {name:shot.name,path:"reference.png"};
const prior = {run:"old",id:"textfunk",platform:5,screenshots:[previous]};
for(const unrelated of [
  {...prior,run:"other"}, {...prior,platform:6}, {...prior,id:"crazy-cycles"},
  {...prior,screenshots:[{...previous,name:"result"}]},
  {...prior,screenshots:[{name:shot.name}]},
]){
  assert.equal(match([unrelated],row,shot,"previous"),undefined);
}
assert.equal(match([prior],row,shot,"previous"),previous);
assert.equal(match([prior],row,{name:shot.name},"previous"),undefined);
row.comparisons.previous.status="incompatible";
assert.equal(match([prior],row,shot,"previous"),undefined);

const exact = runInNewContext(script + `
  archivedImage=async s=>s;
  decodeFrame=async s=>s;
  exactDifference`);
const frame = {width:2,height:1,pixels:{data:left}};
assert.equal((await exact(frame,frame)).changed,0);
assert.equal((await exact(frame,{...frame,pixels:{data:right}})).changed,2);
await assert.rejects(exact(frame,{...frame,width:1}),/Dimensions changed/);
