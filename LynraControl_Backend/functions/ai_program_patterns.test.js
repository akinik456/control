'use strict';
const {test}=require('node:test');
const assert=require('node:assert/strict');
const patterns=require('./ai_program_patterns.json');
const {compileProgram,createAiHandler,MODEL}=require('./ai_program');
const draft=p=>({status:'program',name:p.name,message:p.purpose,rules:p.rules});
test('All reusable examples compile using unchanged validator, with unique targets',()=>{
  assert.equal(patterns.length,4);
  for(const p of patterns){
    const result=compileProgram(draft(p));
    assert.equal(result.formatVersion,4);
    assert.equal(result.controlBlocks[0].groups.length,p.rules.length);
    const targets=p.rules.flatMap(x=>x.actions.map(a=>a.outputIndex));
    assert.equal(new Set(targets).size,targets.length);
  }
});
test('Patterns are supplied as static example data, on Luna, separate from user request',async()=>{
  let calls=0;
  const handler=createAiHandler({db:{},verifyToken:async()=>({uid:'user',firebase:{sign_in_provider:'password'}}),
    getApiKey:()=> 'fake',reserve:async()=>({limit:500,remaining:499,resetAt:123}),
    fetchImpl:async(_,opts)=>{
      calls++;
      const req=JSON.parse(opts.body);
      assert.equal(MODEL,'gpt-6-luna');assert.equal(req.model,MODEL);
      assert.equal(req.reasoning.effort,'low');assert.equal(req.max_output_tokens,4000);
      assert.equal(req.input,'Return JSON only. Yeni istek');
      assert.match(req.instructions,/COMPOSING SEQUENTIAL AND STATEFUL APPLICATIONS/);
      assert.ok(req.instructions.includes(JSON.stringify(patterns)));
      const d=draft(patterns[0]);
      return {ok:true,json:async()=>({status:'completed',output:[{type:'message',content:[{type:'output_text',text:JSON.stringify(d)}]}]})};
    }});
  const r={statusCode:200,set(){},status(n){this.statusCode=n;return this;},json(b){this.body=b;}};
  await handler({method:'POST',is:()=>true,get:()=> 'Bearer fake',body:{prompt:'Yeni istek'}},r);
  assert.equal(r.statusCode,200);assert.equal(r.body.status,'program');assert.equal(calls,1);
});
