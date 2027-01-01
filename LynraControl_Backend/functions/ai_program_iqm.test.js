'use strict';
const {test}=require('node:test');
const assert=require('node:assert/strict');
const {compileProgram,readSession,createAiHandler}=require('./ai_program');
const M=n=>96+n,Q=n=>64+n;
const c=(inputIndex,trigger='highLevel')=>({inputIndex,trigger});
const on=outputIndex=>({type:'setOutput',outputIndex,outputState:true});
const timer=(outputIndex,th,tl,resetInputIndex=0)=>({type:'onOffDelay',outputIndex,
  timerTHMs:th,timerTLMs:tl,resetInputIndex,virtualStart:false,timerRepeat:false,timerRetrigger:false});
const rule=(conditions,actions,operators=[])=>({groups:[{conditions,operators}],groupOperators:[],runPolicy:'repeat',actions});
const draft=(name,rules)=>({status:'program',name,message:'İnceleme ve simülasyon için taslak.',rules});
const counter=(outputIndex,counterInputIndex,counterOn,resetInputIndex,directionInputIndex=0)=>({
  type:'upDownCounter',outputIndex,counterInputIndex,directionInputIndex,resetInputIndex,
  counterStartValue:0,counterOn,counterOff:0});
const cases={
  chain:draft('Zincir',[rule([c(1)],[on(M(32))]),rule([c(M(32))],[on(1)]),rule([c(Q(1))],[on(2)])]),
  fill:draft('İki sayaç',[
    rule([c(1)],[counter(M(1),1,2,M(3))]),
    rule([c(2)],[counter(M(2),2,3,M(3))]),
    rule([c(M(1)),c(M(2))],[{type:'wipingRelay',outputIndex:1,timerTMs:10000,virtualStart:false}],['and']),
    rule([c(Q(1),'fallingEdge')],[timer(M(3),0,100)])]),
  auxiliary:draft('Dahili kaynaklar',[
    rule([c(1)],[on(M(1))]),rule([c(2)],[on(1)]),rule([c(3)],[on(M(2))]),
    rule([c(M(1))],[counter(M(3),M(1),10,M(2),Q(1))]),
    rule([c(Q(1))],[{type:'hoursCounter',outputIndex:M(4),hoursEnableInputIndex:Q(1),resetInputIndex:0,hoursResetAllInputIndex:M(2),hoursTargetMs:1000}]),
    rule([c(M(1))],[{type:'thresholdTrigger',outputIndex:M(6),thresholdInputIndex:M(1),thresholdGateMs:1000,thresholdOn:1,thresholdOff:0}]),
    rule([c(Q(1))],[{type:'stopwatchTimer',outputIndex:M(5),timerTMs:1000,resetInputIndex:M(2),virtualStart:false}])]),
  rtc:draft('RTC ve M',[
    rule([{inputIndex:34,trigger:'highLevel',rtc:{type:'weekly',weekdays:127,startSecond:0,endSecond:86400}}],[on(M(1))]),
    rule([c(M(1))],[on(1)])]),
  capacity:draft('32 zamanlayıcı',Array.from({length:4},(_,i)=>rule([c(1)],
    Array.from({length:8},(_,j)=>timer(M(i*8+j+1),100*(i*8+j+1),0))))),
  latch:draft('Dahili kilit',[
    rule([c(1)],[{type:'setLatch',outputIndex:M(1)}]),
    rule([c(2)],[{type:'resetLatch',outputIndex:M(1)}]),
    rule([c(M(1))],[on(1)])]),
  auxOnly:draft('Yardımcı Q kaynak',[rule([c(1)],[timer(1,100,100,Q(2))])]),
  qOnly:draft('Q geri besleme',[rule([c(Q(1))],[on(2)])]),
};
for(const [name,value] of Object.entries(cases)) test('IQM '+name,()=>{
  const p=compileProgram(value);
  assert.equal(p.formatVersion,4);
  assert.ok(p.controlBlocks[0].groups.length);
  if(name==='chain'){
    assert.deepEqual(p.controlBlocks[0].groups.map(r=>r.conditions[0].inputIndex),[1,128,65]);
    assert.deepEqual(p.controlBlocks[0].groups.map(r=>r.actions[0].outputIndex),[128,1,2]);
  }
});
test('Reject invalid address domains, marker 33, special auxiliary, competing M writers',()=>{
  for(const mut of [
    p=>p.rules[0].groups[0].conditions[0].inputIndex=5,
    p=>p.rules[0].groups[0].conditions[0].inputIndex=69,
    p=>p.rules[0].groups[0].conditions[0].inputIndex=96,
    p=>p.rules[0].actions[0].outputIndex=65,
    p=>p.rules[0].actions[0].outputIndex=129,
    p=>p.rules[0].actions[0].outputIndex=0,
    p=>p.rules[0].actions[0].outputIndex='128',
    p=>p.rules[1].actions[0].outputIndex=128,
  ]) { const p=structuredClone(cases.chain);mut(p);assert.throws(()=>compileProgram(p)); }
  for(const invalid of [33,34,5,69,129,-1]) {
    const p=structuredClone(cases.auxOnly);p.rules[0].actions[0].resetInputIndex=invalid;
    assert.throws(()=>compileProgram(p));
  }
  const p=structuredClone(cases.auxiliary);p.rules[3].actions[0].resetInputIndex=M(1);
  assert.throws(()=>compileProgram(p));
});
test('V2 and V3 preserved; V4 only when used',()=>{
  assert.equal(compileProgram(draft('I/O',[rule([c(1)],[on(1)])])).formatVersion,2);
  const p=structuredClone(cases.rtc);p.rules.pop();p.rules[0].actions[0].outputIndex=1;
  assert.equal(compileProgram(p).formatVersion,3);
});
test('V4 session context and real handler contract with mocked model response',async()=>{
  const history=[{role:'user',content:'I1, M32 ve Q1 kullan.'},{role:'assistant',content:'Taslak hazır.'}];
  const body={prompt:'Q2 de Q1 durumunu takip etsin.',history,previousDraft:cases.chain};
  assert.deepEqual(readSession(body).previousDraft,cases.chain);
  const h=createAiHandler({db:{},verifyToken:async()=>({uid:'user',firebase:{sign_in_provider:'password'}}),
    getApiKey:()=> 'fake',reserve:async()=>({limit:500,remaining:499,resetAt:123}),
    fetchImpl:async(_,opts)=>{
      const req=JSON.parse(opts.body);
      assert.ok(req.instructions.includes('M1..M32'));
      assert.ok(req.instructions.includes('65..68'));
      assert.ok(req.instructions.includes('previous completed PLC scan'));
      assert.ok(req.input.includes('previousValidatedDraft'));
      return {ok:true,json:async()=>({status:'completed',output:[{type:'message',content:[{type:'output_text',text:JSON.stringify(cases.chain)}]}]})};
    }});
  let result,code=200;
  await h({method:'POST',is:()=>true,get:()=> 'Bearer test',body},
    {set(){},status(n){code=n;return this;},json(v){result=v;}});
  assert.equal(code,200);assert.equal(result.program.formatVersion,4);
  assert.equal(result.quota.remaining,499);assert.deepEqual(result.draftContext,cases.chain);
});
module.exports={cases};
