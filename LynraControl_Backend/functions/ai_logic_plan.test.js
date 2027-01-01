'use strict';
const {test}=require('node:test');
const assert=require('node:assert/strict');
const {lowerLogicPlan}=require('./ai_logic_plan');
const {compileProgram,createAiHandler,readSession}=require('./ai_program');
const plan=logicPlan=>({status:'program',name:'SIM',message:'Simülasyon taslağı',logicPlan});
const tiny=plan([{target:'M1',when:'!I1'},{target:'M2',when:'(M2 | (M1 & I1)) & !I2'},{target:'Q1',when:'M2 & !I2'}]);
function evaluate(r,bits) {
  const operator=(a,b,op)=>op==='and'?a&&b:a||b;
  const evg=g=>g.conditions.reduce((a,c,i)=>{
    const v=bits[c.inputIndex]===true;const b=c.trigger==='highLevel'?v:!v;
    return i===0?b:operator(a,b,g.operators[i-1]);
  },false);
  return r.groups.reduce((a,g,i)=>i===0?evg(g):operator(a,evg(g),r.groupOperators[i-1]),false);
}
test('Boolean expressions lower correctly across all input combinations',()=>{
  const variants=[
    ['I1 | I2 & !I3', (a,b,c)=>a||b&&!c],
    ['(I1 | I2) & (!I3 | I4)',(a,b,c,d)=>(a||b)&&(!c||d)],
    ['I1 | (I2 & (I3 | !I4))',(a,b,c,d)=>a||(b&&(c||!d))],
    ['!(I1 & (I2 | I3)) & I4',(a,b,c,d)=>!(a&&(b||c))&&d],
    ['!((I1 & I2) | (I3 & !I4))',(a,b,c,d)=>!((a&&b)||(c&&!d))],
    ['!!I1 & I2',(a,b)=>a&&b]
  ];
  for(const [when,expected] of variants){
    const x=plan([{target:'Q1',when}]); const r=lowerLogicPlan(x).rules[0];
    compileProgram(x);
    for(let i=0;i<16;i++){
      const v=[1,2,3,4].map((_,j)=>!!(i&(1<<j)));
      assert.equal(evaluate(r,{1:v[0],2:v[1],3:v[2],4:v[3]}),expected(...v),when+' '+i);
    }
  }
});
test('Address encoding, timers and format selection use ordinary compiler',()=>{
  const source=plan([{target:'M32',when:'Q4 & !I2',onMs:1500,offMs:50,reset:'M1'}]);
  const p=compileProgram(source);const r=p.controlBlocks[0].groups[0],a=r.actions[0];
  assert.equal(p.formatVersion,4);assert.equal(a.outputIndex,128);assert.equal(a.resetInputIndex,97);
  assert.equal(a.timerTHMs,1500);assert.deepEqual(r.conditions.map(c=>c.inputIndex),[68,2]);
  assert.equal(compileProgram(plan([{target:'Q1',when:'I1'}])).formatVersion,2);
});
test('Reject invalid signal domains, code, too many leaves, mixed schema, duplicate target, incomplete timer',()=>{
  for(const r of [
    {target:'I1',when:'I2'},{target:'M33',when:'I2'},{target:'Q1',when:'I5'},
    {target:'Q1',when:'I1; process.exit()'},{target:'Q1',when:'I1 && I2'},
    {target:'Q1',when:'I1 | I2 | I3 | I4 | M1'},{target:'Q1',when:'(I1|I2'},
    {target:'Q1',when:'I1',onMs:100},{target:'Q1',when:'I1',onMs:-1,offMs:0,reset:'0'},
    {target:'Q1',when:'I1',onMs:100,offMs:0,reset:'I5'},{target:'Q1',when:'I1',extra:'x'},
    {target:'Q1',when:'I1',onMs:100,offMs:0,reset:'I1'}
  ]) assert.throws(()=>compileProgram(plan([r])));
  assert.throws(()=>compileProgram(plan([{target:'M1',when:'I1'},{target:'M1',when:'I2'}])));
  assert.throws(()=>compileProgram({...tiny,rules:[]}));
  assert.throws(()=>compileProgram(plan(Array.from({length:33},()=>({target:'Q1',when:'I1'})))));
});
test('Compact plan goes through normal session/handler/repair, no Flutter schema changes',async()=>{
  const history=[{role:'user',content:'İlk istek'},{role:'assistant',content:'Taslak hazır'}];
  assert.deepEqual(readSession({prompt:'Güncelle',history,previousDraft:tiny}).previousDraft,tiny);
  const bad=plan([{target:'M33',when:'I1'}]);let calls=0;
  const handler=createAiHandler({db:{},verifyToken:async()=>({uid:'user',firebase:{sign_in_provider:'password'}}),getApiKey:()=> 'fake',
   reserve:async()=>({limit:500,remaining:499-calls,resetAt:123}),
   fetchImpl:async(_,opts)=>{
    const req=JSON.parse(opts.body);assert.match(req.instructions,/COMPACT LOGIC PLAN/);
    if(calls===1){assert.match(req.input,/invalid signal/);assert.match(req.input,/M33/);}
    const d=[bad,tiny][calls++];return {ok:true,json:async()=>({status:'completed',output:[{type:'message',content:[{type:'output_text',text:JSON.stringify(d)}]}]})};
   }});
  const r={statusCode:200,set(){},status(n){this.statusCode=n;return this;},json(x){this.body=x;}};
  await handler({method:'POST',is:()=>true,get:()=> 'Bearer fake',body:{prompt:'Start stop'}},r);
  assert.equal(r.statusCode,200);assert.equal(r.body.status,'program');assert.equal(r.body.program.formatVersion,4);
  assert.equal(r.body.repairAttempts,1);assert.equal(r.body.generationMode,'logicPlan');assert.deepEqual(r.body.draftContext,tiny);assert.equal(calls,2);
});
// Known working reference is a test only; never included in model context.
const fan=plan([
 {target:'M1',when:'!I1'},
 {target:'M2',when:'M1 & I1 & !I2 & !M10'},
 {target:'M3',when:'(M3 | M2) & !I2 & !M10'},
 {target:'M4',when:'(M4 | I3) & Q1 & !I2'},
 {target:'M5',when:'(M5 | I4) & Q2 & !I2'},
 {target:'M6',when:'Q1 & !I3',onMs:5000,offMs:0,reset:'I2'},
 {target:'M7',when:'Q2 & !I4',onMs:5000,offMs:0,reset:'I2'},
 {target:'M8',when:'(M6 | (M4 & !I3)) & !I2'},
 {target:'M9',when:'(M7 | (M5 & !I4)) & !I2'},
 {target:'M10',when:'(M10 | M8 | M9) & !I2'},
 {target:'M11',when:'M4 & !M6 & !M8 & !M10'},
 {target:'Q1',when:'M3 & !M10 & !I2'},
 {target:'Q2',when:'M11 & Q1 & !M10 & !I2'},
 {target:'Q3',when:'M10 & !I2'}
]);
test('Known 14-rule reference accepts compact equations',()=>{
 const p=compileProgram(fan);assert.equal(p.formatVersion,4);assert.equal(p.controlBlocks[0].groups.length,14);
});
module.exports={fan};
