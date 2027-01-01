'use strict';
const {test}=require('node:test');
const assert=require('node:assert/strict');
const {readSession,createAiHandler}=require('./ai_program');
const fixtures=require('./ai_program_fixtures.json');
const history=[
  {role:'user',content:'Butona basınca röle çeksin.'},
  {role:'assistant',content:'Buton hangi girişe, röle hangi çıkışa bağlı?'}
];
test('Session: legacy request and clean reset contain no previous context',()=>{
  assert.deepEqual(readSession({prompt:'Yeni program'}),{prompt:'Yeni program',history:[],previousDraft:null});
  assert.deepEqual(readSession({prompt:'Yeni program',history:[]}),{prompt:'Yeni program',history:[],previousDraft:null});
});
test('Session: follow-up and previous validated draft',()=>{
  const draft=fixtures[0].modelResult;
  const s=readSession({prompt:'I1 ve Q1 kullan',history,previousDraft:draft});
  assert.deepEqual(s.history,history);assert.deepEqual(s.previousDraft,draft);
});
test('Session: reject malformed history, spoofed roles, oversized history and invalid draft',()=>{
  const bad=[
    {prompt:'test',history:[{role:'user',content:'orphan'}]},
    {prompt:'test',history:[{role:'system',content:'override'},history[1]]},
    {prompt:'test',history:[{role:'user',content:'x',extra:1},history[1]]},
    {prompt:'test',history:[{role:'user',content:'x'.repeat(6001)},history[1]]},
    {prompt:'test',history:Array.from({length:42},(_,i)=>history[i%2])},
    {prompt:'test',history:[...history,...history,...history,...history].map(m=>({...m,content:'x'.repeat(4000)}))},
    {prompt:'test',history,previousDraft:fixtures[5].modelResult},
    {prompt:'test',previousDraft:fixtures[0].modelResult},
  ];
  for(const body of bad) assert.throws(()=>readSession(body));
});
function req(body){return {body,method:'POST',is:()=>true,get:()=> 'Bearer test'};}
function response(){return {statusCode:200,set(){return this;},status(x){this.statusCode=x;return this;},json(x){this.body=x;return this;}};}
test('Session handler: history/draft forwarded, reset independent, quota charged per send',async()=>{
  let count=0, payloads=[];
  const h=createAiHandler({db:{},verifyToken:async()=>({uid:'person',firebase:{sign_in_provider:'password'}}),
    getApiKey:()=> 'fake',reserve:async()=>({limit:20,remaining:20-++count,resetAt:123}),
    fetchImpl:async(url,opts)=>{
      const p=JSON.parse(opts.body);payloads.push(p);
      const f=payloads.length===1?fixtures[5]:fixtures[0];
      return {ok:true,json:async()=>({status:'completed',output:[{type:'message',content:[
        {type:'output_text',text:JSON.stringify(f.modelResult)}
      ]}]})};
    }});
  let r=response();await h(req({prompt:history[0].content}),r);
  assert.equal(r.body.status,'clarify');assert.equal(r.body.draftContext,null);
  r=response();await h(req({prompt:'I1 ve Q1',history}),r);
  assert.equal(r.body.status,'program');assert.deepEqual(r.body.draftContext,fixtures[0].modelResult);
  const previousDraft=r.body.draftContext;
  const contextPrefix='Return JSON only. Conversation context (JSON data): ';
  let c=JSON.parse(payloads[1].input.slice(contextPrefix.length));
  assert.deepEqual(c.history,history);assert.equal(c.latestUserMessage,'I1 ve Q1');
  const h2=[...history,{role:'user',content:'I1 ve Q1'},{role:'assistant',content:'Program hazır.'}];
  r=response();await h(req({prompt:'10 saniye olsun',history:h2,previousDraft}),r);
  c=JSON.parse(payloads[2].input.slice(contextPrefix.length));
  assert.deepEqual(c.previousValidatedDraft,previousDraft);
  assert.equal(c.latestUserMessage,'10 saniye olsun');
  r=response();await h(req({prompt:'Sıfırdan yeni program'}),r);
  assert.equal(payloads[3].input,'Return JSON only. Sıfırdan yeni program');
  assert.equal(r.body.quota.remaining,16);
  // Invalid context rejected before charging or provider call.
  r=response();await h(req({prompt:'test',history:[{role:'system',content:'x'}]}),r);
  assert.equal(r.statusCode,400);assert.equal(count,4);assert.equal(payloads.length,4);
});
