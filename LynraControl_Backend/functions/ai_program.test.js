'use strict';
const {test}=require('node:test');
const assert=require('node:assert/strict');
const {compileProgram,createAiHandler,reserveDaily,DAILY_USER,DAILY_GLOBAL}=require('./ai_program');
const fixtures=require('./ai_program_fixtures.json');

for(const f of fixtures) test('Python parity: '+f.name,()=>assert.deepEqual(compileProgram(f.modelResult),f.program));
test('Invalid drafts fail closed',()=>{
  const a=structuredClone(fixtures[0].modelResult);a.rules[0].groups[0].operators=[];
  assert.throws(()=>compileProgram(a));
  const b=structuredClone(fixtures[1].modelResult);b.rules[0].actions[0].resetInputIndex=1;
  assert.throws(()=>compileProgram(b));
  const c=structuredClone(fixtures[3].modelResult);c.rules[0].groups[0].conditions[0].rtc.weekdays=0;
  assert.throws(()=>compileProgram(c));
  const d=structuredClone(fixtures[0].modelResult);d.rules[1].actions[0].timerTHMs=Number.MAX_SAFE_INTEGER+1;
  assert.throws(()=>compileProgram(d));
  const e=structuredClone(fixtures[5].modelResult);e.rules=fixtures[0].modelResult.rules;
  assert.throws(()=>compileProgram(e));
});
function fakeDb() {
  const values=new Map();
  // Serialized transactions simulate atomic commits, including concurrent requests.
  let chain=Promise.resolve();
  return {values,collection:n=>({doc:id=>n+'/'+id}),runTransaction(fn){
    const job=chain.then(async()=>{
      const writes=new Map();
      const result=await fn({
        get:async k=>({exists:values.has(k),data:()=>values.get(k)}),
        set:(k,v)=>writes.set(k,v)
      });
      for(const [k,v] of writes) values.set(k,v);
      return result;
    });
    chain=job.catch(()=>{});
    return job;
  }};
}
test('Quota: atomic user limit and UTC reset',async()=>{
  const db=fakeDb(),now=Date.parse('2026-12-31T12:00:00Z');
  const attempts=await Promise.allSettled(Array.from({length:DAILY_USER+3},()=>reserveDaily(db,'person',now)));
  assert.equal(attempts.filter(x=>x.status==='fulfilled').length,DAILY_USER);
  assert.equal(attempts.filter(x=>x.status==='rejected'&&x.reason.code==='DAILY_LIMIT').length,3);
  assert.equal((await reserveDaily(db,'person',now+86400000)).remaining,DAILY_USER-1);
});
test('Quota: global cap and device block',async()=>{
  const db=fakeDb(),now=Date.parse('2026-12-31T12:00:00Z');
  for(let i=0;i<DAILY_GLOBAL;i++) await reserveDaily(db,'person'+i,now);
  await assert.rejects(reserveDaily(db,'extra',now),e=>e.code==='GLOBAL_LIMIT');
  db.values.set('deviceByAuthUid/device',{deviceId:'device'});
  await assert.rejects(reserveDaily(db,'device',now),e=>e.code==='DEVICE_ACCOUNT');
});
function req(body={prompt:'Test'},auth='Bearer test',method='POST') {
  return {body,method,is:()=>true,get:()=>auth};
}
function response() {
  return {statusCode:200,headers:{},set(k,v){this.headers[k]=v;return this;},
    status(n){this.statusCode=n;return this;},json(x){this.body=x;return this;}};
}
function success(f) {
  return {ok:true,json:async()=>({status:'completed',output:[{type:'message',content:[
    {type:'output_text',text:JSON.stringify(f.modelResult)}
  ]}],usage:{input_tokens:100,output_tokens:50}})};
}
test('Handler: auth, payload checks, program, clarify, quota, invalid output, provider failure',async()=>{
  let calls=0,reservations=0,mode='program',usedPrompt='';
  const handler=createAiHandler({db:{},
    verifyToken:async t=>{if(t!=='test')throw new Error('auth');return {uid:'person',firebase:{sign_in_provider:'password'}};},
    getApiKey:()=> 'fake',reserve:async()=>{reservations++; if(mode==='quota')throw Object.assign(new Error('quota'),{});return {limit:20,remaining:19,resetAt:123};},
    fetchImpl:async(url,opts)=>{
      calls++; const p=JSON.parse(opts.body);usedPrompt=p.input;
      assert.equal(url,'https://api.openai.com/v1/responses');
      assert.equal(p.model,'gpt-6-luna');assert.equal(p.text.format.type,'json_object');
      assert.equal(p.store,false);assert.equal(p.max_output_tokens,4000);
      if(mode==='upstream') return {ok:false,status:429};
      if(mode==='invalid') {const f=structuredClone(fixtures[0]);f.modelResult.rules[0].groups=[];return success(f);}
      return success(mode==='clarify'?fixtures[5]:fixtures[0]);
    }
  });
  let r=response();await handler(req({},''),r);assert.equal(r.statusCode,401);
  r=response();await handler(req({prompt:'x',model:'other'}),r);assert.equal(r.statusCode,400);
  assert.equal(calls,0);assert.equal(reservations,0);
  r=response();await handler(req(),r);assert.equal(r.statusCode,200);assert.equal(r.body.status,'program');
  assert.deepEqual(r.body.program,fixtures[0].program);assert.equal(r.body.quota.remaining,19);
  assert.equal(usedPrompt,'Return JSON only. Test');assert.equal(calls,1);
  mode='clarify';r=response();await handler(req(),r);assert.equal(r.body.status,'clarify');assert.equal(r.body.program,null);
  mode='invalid';r=response();await handler(req(),r);assert.equal(r.statusCode,422);assert.equal(r.body.program,undefined);
  mode='upstream';r=response();await handler(req(),r);assert.equal(r.statusCode,503);
  assert.equal(reservations,6);assert.equal(calls,6);
});
test('Handler: real quota rejection does not call OpenAI',async()=>{
  const db=fakeDb();
  for(let i=0;i<DAILY_USER;i++)await reserveDaily(db,'person');
  const handler=createAiHandler({db,verifyToken:async()=>({uid:'person',firebase:{sign_in_provider:'password'}}),
    getApiKey:()=> 'fake',fetchImpl:async()=>{throw new Error('Must not call provider');}});
  const r=response();await handler(req(),r);assert.equal(r.statusCode,429);assert.equal(r.body.code,'DAILY_LIMIT');
});
