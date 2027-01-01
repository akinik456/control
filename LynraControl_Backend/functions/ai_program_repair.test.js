'use strict';
const {test}=require('node:test');
const assert=require('node:assert/strict');
const {compileProgram,createAiHandler,reserveDaily,DAILY_USER}=require('./ai_program');
const rule=(inputIndex,trigger,outputIndex)=>({groups:[{conditions:[{inputIndex,trigger}],operators:[]}],
 groupOperators:[],runPolicy:'repeat',actions:[{type:'setOutput',outputIndex,outputState:true}]});
const valid={status:'program',name:'Test',message:'Taslak',rules:[rule(1,'highLevel',97),rule(97,'highLevel',1)]};
function badEdge(){const x=structuredClone(valid);x.rules[1].groups[0].conditions[0].trigger='risingEdge';return x;}
function badAddress(){const x=structuredClone(valid);x.rules[1].actions[0].outputIndex=65;return x;}
const clarify={status:'clarify',name:'',message:'Hangi giriş?',rules:[]};
const unsupported={status:'unsupported',name:'',message:'Bu işlev desteklenmiyor.',rules:[]};
const jsonResponse=result=>({ok:true,json:async()=>({status:'completed',output:[{type:'message',content:[
 {type:'output_text',text:JSON.stringify(result)}]}],usage:{input_tokens:100,output_tokens:50}})});
function response(){return {statusCode:200,set(){return this;},status(n){this.statusCode=n;return this;},json(x){this.body=x;return this;}};}
function make(sequence,{reserve,verifyToken}={}){
 const payloads=[];let reservations=0;
 const h=createAiHandler({db:{},verifyToken:verifyToken|| (async()=>({uid:'user',firebase:{sign_in_provider:'password'}})),
 getApiKey:()=> 'fake',reserve:reserve|| (async()=>({limit:500,remaining:500-++reservations,resetAt:123})),
 fetchImpl:async(_,opts)=>{
  payloads.push(JSON.parse(opts.body));const x=sequence[payloads.length-1];
  if(x===undefined)throw Error('Unexpected upstream call');
  if(x.providerFailure)return {ok:false,status:503};
  if(x.raw)return {ok:true,json:async()=>x.raw};
  return jsonResponse(x);
 }});
 return {payloads,get reservations(){return reservations;},async send(body={prompt:'I1 M1, M1 Q1'},auth='Bearer test'){
  const r=response();await h({method:'POST',is:()=>true,get:()=>auth,body},r);return r;
 }};
}
test('First correction succeeds; diagnostic/context forwarded; usage summed and quota charged twice',async()=>{
 const f=make([badEdge(),valid]);
 const r=await f.send();
 assert.equal(r.statusCode,200);assert.equal(r.body.program.formatVersion,4);
 assert.equal(r.body.repairAttempts,1);assert.equal(r.body.quota.remaining,498);
 assert.equal(r.body.repairDiagnostics.length,1);assert.match(r.body.repairDiagnostics[0].location,/Kural 2/);
 assert.deepEqual(r.body.usage,{inputTokens:200,outputTokens:100});
 assert.equal(f.reservations,2);assert.equal(f.payloads.length,2);
 const prefix='Return JSON only. Correction context (JSON data): ';
 const context=JSON.parse(f.payloads[1].input.slice(prefix.length));
 assert.equal(context.validationDiagnostic.location,'Kural 2');
 assert.match(context.validationDiagnostic.reason,/Output command level/);
 assert.deepEqual(context.rejectedDraft,badEdge());
 assert.equal(context.latestUserMessage,'I1 M1, M1 Q1');
 assert.match(f.payloads[1].instructions,/do not remove interlocks/);
 assert.deepEqual(r.body.draftContext,valid);
});
test('Two errors then valid; exact action path and final quota/usage',async()=>{
 const f=make([badEdge(),badAddress(),valid]);const r=await f.send();
 assert.equal(r.statusCode,200);assert.equal(r.body.repairAttempts,2);
 assert.equal(r.body.quota.remaining,497);assert.equal(r.body.usage.outputTokens,150);
 const c=JSON.parse(f.payloads[2].input.split('Correction context (JSON data): ')[1]);
 assert.match(c.validationDiagnostic.location,/Kural 2.*İşlem 1/);
 assert.match(c.validationDiagnostic.reason,/outputIndex/);
 assert.equal(f.payloads.length,3);
});
test('Exhausted correction attempts: 422, useful diagnostic and no invalid draft',async()=>{
 const f=make([badAddress(),badAddress(),badAddress()]);const r=await f.send();
 assert.equal(r.statusCode,422);assert.equal(r.body.code,'INVALID_DRAFT');
 assert.equal(r.body.repairAttempts,2);assert.equal(r.body.quota.remaining,497);
 assert.match(r.body.diagnostic.location,/Kural 2.*İşlem 1/);
 assert.match(r.body.diagnostic.message,/outputIndex/);
 assert.equal(r.body.program,undefined);assert.equal(r.body.draftContext,undefined);
 assert.equal(f.payloads.length,3);
});
test('No retry for valid clarify/unsupported or provider refusal; clarification after repair allowed',async()=>{
 for(const value of [clarify,unsupported]){
  const f=make([value]);const r=await f.send();
  assert.equal(r.statusCode,200);assert.equal(r.body.status,value.status);
  assert.equal(r.body.repairAttempts,0);assert.equal(f.payloads.length,1);
 }
 const f=make([{raw:{status:'completed',output:[{type:'message',content:[{type:'refusal',refusal:'UNTRUSTED'}]}]}}]);
 const r=await f.send();assert.equal(r.statusCode,422);assert.equal(f.payloads.length,1);
 assert.equal(r.body.diagnostic.reason,'Model refused');assert.ok(!JSON.stringify(r.body).includes('UNTRUSTED'));
 const g=make([badEdge(),clarify,clarify]);const c=await g.send();
 assert.equal(c.statusCode,200);assert.equal(c.body.status,'clarify');assert.equal(c.body.program,null);
 assert.equal(c.body.repairAttempts,2);
});
function fakeDb(){
 const data=new Map();
 return {collection:name=>({doc:id=>name+'/'+id}),runTransaction:async fn=>fn({
  get:async k=>({exists:data.has(k),data:()=>data.get(k)}),set:(k,v)=>data.set(k,v)
 })};
}
test('Quota exhausted before repair: no additional model call',async()=>{
 const db=fakeDb();for(let i=0;i<DAILY_USER-1;i++) await reserveDaily(db,'user');
 const f=make([badEdge()],{reserve:()=>reserveDaily(db,'user')});
 const r=await f.send();
 assert.equal(r.statusCode,429);assert.equal(r.body.code,'DAILY_LIMIT');assert.equal(r.body.quota.remaining,0);
 assert.equal(f.payloads.length,1);assert.equal(r.body.program,undefined);
});
test('Provider failure after first invalid draft is not retried',async()=>{
 const f=make([badEdge(),{providerFailure:true}]);const r=await f.send();
 assert.equal(r.statusCode,503);assert.equal(r.body.quota.remaining,498);assert.equal(f.payloads.length,2);
});
test('Repair preserves earlier conversation and validated draft; no user/model text in diagnostic',async()=>{
 const p=badAddress();p.name='NOT_A_DIAGNOSTIC_SECRET';
 const f=make([p,valid]);
 const history=[{role:'user',content:'İlk istek'},{role:'assistant',content:'Taslak hazır'}];
 const r=await f.send({prompt:'Q1 ekle',history,previousDraft:valid});
 assert.equal(r.statusCode,200);
 const c=JSON.parse(f.payloads[1].input.split('Correction context (JSON data): ')[1]);
 assert.deepEqual(c.history,history);assert.deepEqual(c.previousValidatedDraft,valid);
 assert.ok(!JSON.stringify(c.validationDiagnostic).includes(p.name));
});
test('No upstream calls on invalid user/session/auth',async()=>{
 const f=make([]);assert.equal((await f.send({prompt:''})).statusCode,400);
 assert.equal((await f.send({prompt:'x'},'')).statusCode,401);assert.equal(f.payloads.length,0);
});
test('Invalid schema still fails closed; no validator loosened',()=>{
 assert.throws(()=>compileProgram(badAddress()));
 assert.throws(()=>compileProgram(badEdge()));
 const x=structuredClone(valid);x.rules[0].actions[0].privateValue='secret';
 assert.throws(()=>compileProgram(x),e=>!e.message.includes('secret'));
});

const answeredHistory=[{role:'user',content:'I1 buton, Q1 röle.'},
 {role:'assistant',content:'Hangi giriş?'}];
const followup={prompt:'I1 giriş olarak kullanılacak.',history:answeredHistory};
test('Answered clarification reviewed against complete history and becomes valid program',async()=>{
 const f=make([clarify,valid]);const r=await f.send(followup);
 assert.equal(r.body.status,'program');assert.equal(f.reservations,2);
 const c=JSON.parse(f.payloads[1].input.split('Reply review context (JSON data): ')[1]);
 assert.deepEqual(c.history,answeredHistory);assert.equal(c.latestUserMessage,followup.prompt);
 assert.deepEqual(c.proposedReply,{status:'clarify',message:clarify.message});
 assert.match(f.payloads[1].instructions,/do not repeat it/);
 assert.equal(r.body.repairDiagnostics[0].reason,'Clarification review');
});
test('Exact repeat even after review fails honestly, without a fourth call',async()=>{
 const f=make([clarify,{...clarify,message:'HANGİ GİRİŞ ?'}]);const r=await f.send(followup);
 assert.equal(r.statusCode,422);assert.equal(r.body.diagnostic.reason,'Repeated clarification');
 assert.equal(r.body.program,undefined);assert.equal(f.reservations,2);
});
test('Genuine new missing requirement remains a clarification after review',async()=>{
 const missing={...clarify,message:'Gecikme kaç saniye?'};
 const f=make([missing,missing]);const r=await f.send(followup);
 assert.equal(r.statusCode,200);assert.equal(r.body.status,'clarify');
 assert.equal(r.body.message,missing.message);assert.equal(f.reservations,2);
});
test('Unsupported after rejected draft is reviewed and may become valid',async()=>{
 const f=make([badAddress(),unsupported,valid]);const r=await f.send();
 assert.equal(r.body.status,'program');assert.equal(f.reservations,3);
 const c=JSON.parse(f.payloads[2].input.split('Reply review context (JSON data): ')[1]);
 assert.deepEqual(c.rejectedDraft,badAddress());assert.match(c.validationDiagnostic.reason,/outputIndex/);
 assert.equal(r.body.repairDiagnostics[1].reason,'Capability review');
});
test('Unsupported after failed draft cannot masquerade as device limitation',async()=>{
 const f=make([badAddress(),unsupported,unsupported]);const r=await f.send();
 assert.equal(r.statusCode,422);assert.equal(r.body.diagnostic.reason,'Draft construction failed');
 assert.equal(r.body.program,undefined);assert.equal(f.reservations,3);
 assert.match(r.body.diagnostic.message,/Son taslak hatası:.*outputIndex/);
});
test('A genuine unsupported followup can be confirmed when no draft rejected',async()=>{
 const f=make([unsupported,unsupported]);const r=await f.send(followup);
 assert.equal(r.statusCode,200);assert.equal(r.body.status,'unsupported');assert.equal(f.reservations,2);
});
test('A failed generation is never presented as unsupported, nor forces another call',async()=>{
 const f=make([{status:'failed',name:'',message:'Taslak kuramadım.',rules:[]}]);const r=await f.send();
 assert.equal(r.statusCode,422);assert.equal(r.body.diagnostic.reason,'Draft construction failed');
 assert.equal(f.reservations,1);assert.equal(r.body.program,undefined);
});
test('Review and repair share three calls, invalid candidate still rejected',async()=>{
 const f=make([clarify,badEdge(),badAddress()]);const r=await f.send(followup);
 assert.equal(r.statusCode,422);assert.equal(r.body.repairAttempts,2);assert.equal(f.reservations,3);
});
test('Invalid condition ID reports inputIndex, not missing rtc',()=>{
 const x=structuredClone(valid);x.rules[0].groups[0].conditions[0].inputIndex=64;
 assert.throws(()=>compileProgram(x),e=>e.message.includes('inputIndex')&&!e.message.includes('missing fields'));
 x.rules[0].groups[0].conditions[0].inputIndex=34;
 assert.throws(()=>compileProgram(x),e=>e.message.includes('missing fields: rtc'));
});
