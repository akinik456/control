'use strict';

// A restricted boolean expression parser. No eval, code execution, implicit
// allocation, or change to the PLC engine. All generated rules use the
// existing strict AI IR validator/compiler.
class PlanError extends Error {}
const fail=(path,reason)=>{throw new PlanError(path+': '+reason);};
const plain=v=>v!==null&&typeof v==='object'&&!Array.isArray(v);
const shape=(v,keys)=>plain(v)&&Object.keys(v).length===keys.length&&keys.every(k=>Object.hasOwn(v,k));
function signal(s,target,path){
 if(typeof s!=='string'||! /^(?:I[1-4]|Q[1-4]|M(?:[1-9]|[12][0-9]|3[0-2]))$/.test(s)||
    (target&&s.startsWith('I'))) fail(path,'invalid signal');
 const n=Number(s.slice(1));
 return s[0]==='I'?n:s[0]==='Q'?(target?n:64+n):96+n;
}
function expression(src,path){
 if(typeof src!=='string'||src.length===0||src.length>256)fail(path,'invalid expression length');
 const ts=[];let i=0;
 while(i<src.length){
  if(/\s/.test(src[i])){i++;continue;}
  const m=/^(?:[!&|()]|[IQM][0-9]+)/.exec(src.slice(i));
  if(!m)fail(path,'invalid expression token');
  ts.push(m[0]);i+=m[0].length;
  if(ts.length>64)fail(path,'expression too complex');
 }
 let pos=0,leaves=0;
 function primary(depth){
  if(depth>16)fail(path,'expression nesting too deep');
  if(ts[pos]==='('){pos++;const x=or(depth+1);if(ts[pos++]!==')')fail(path,'missing closing parenthesis');return x;}
  const tok=ts[pos++];
  if(!tok||! /^[IQM]/.test(tok))fail(path,'expected signal');
  const inputIndex=signal(tok,false,path);
  if(++leaves>4) fail(path,'more than four conditions; split into a distinct marker rule');
  return {inputIndex,neg:false};
 }
 function not(depth){
  if(depth>16)fail(path,'expression nesting too deep');
  if(ts[pos]==='!'){pos++;return {op:'not',child:not(depth+1)};}
  return primary(depth);
 }
 function and(depth){
  let x=not(depth);
  while(ts[pos]==='&'){pos++;x={op:'and',left:x,right:not(depth)};}
  return x;
 }
 function or(depth){
  let x=and(depth);
  while(ts[pos]==='|'){pos++;x={op:'or',left:x,right:and(depth)};}
  return x;
 }
 const root=or(0);if(pos!==ts.length)fail(path,'unexpected trailing token');
 function nnf(x,neg=false){
  if(x.op==='not')return nnf(x.child,!neg);
  if(!x.op)return {inputIndex:x.inputIndex,trigger:neg?'lowLevel':'highLevel'};
  return {op:neg?(x.op==='and'?'or':'and'):x.op,left:nnf(x.left,neg),right:nnf(x.right,neg)};
 }
 return nnf(root);
}
const leaf=x=>!x.op;
// A Group evaluates a left-associative chain. Reordering commutative operands
// is valid because all conditions read the same immutable scan snapshot.
function group(x){
 if(leaf(x))return {conditions:[x],operators:[]};
 let a=x.left,b=x.right;
 if(!leaf(b)&&leaf(a))[a,b]=[b,a];
 if(!leaf(b))return null;
 const g=group(a);if(!g)return null;
 return {conditions:[...g.conditions,b],operators:[...g.operators,x.op]};
}
function groups(x,path){
 const g=group(x);
 if(g)return {groups:[g],groupOperators:[]};
 // With <=4 leaves, the only irreducible case is two binary subexpressions
 // (e.g. (A&B)|(C&D)), which map directly to two condition groups.
 const a=group(x.left),b=group(x.right);
 if(!a||!b)fail(path,'split expression into a distinct marker rule');
 return {groups:[a,b],groupOperators:[x.op]};
}
function lowerLogicPlan(root){
 if(!shape(root,['status','name','message','logicPlan'])||root.status!=='program'||
    !Array.isArray(root.logicPlan)||root.logicPlan.length<1||root.logicPlan.length>32)
  fail('logicPlan','invalid plan envelope');
 const rules=root.logicPlan.map((r,i)=>{
  const path='logicPlan rule '+(i+1);
  const timed=shape(r,['target','when','onMs','offMs','reset']);
  if(!timed&&!shape(r,['target','when']))fail(path,'invalid rule fields');
  const outputIndex=signal(r.target,true,path);
  const conditions=groups(expression(r.when,path),path);
  let action={type:'setOutput',outputIndex,outputState:true};
  if(timed){
   for(const key of ['onMs','offMs'])if(!Number.isSafeInteger(r[key])||r[key]<0||r[key]>0xffffffff)
    fail(path,'invalid timer duration');
   const resetInputIndex=r.reset==='0'?0:signal(r.reset,false,path);
   action={type:'onOffDelay',outputIndex,timerTHMs:r.onMs,timerTLMs:r.offMs,resetInputIndex,
    virtualStart:false,timerRepeat:false,timerRetrigger:false};
  }
  return {...conditions,runPolicy:'repeat',actions:[action]};
 });
 return {status:'program',name:root.name,message:root.message,rules};
}
module.exports={lowerLogicPlan,PlanError};
