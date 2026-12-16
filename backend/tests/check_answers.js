'use strict';
const assert = require('node:assert/strict');
const fs = require('node:fs'), path = require('node:path'), vm = require('node:vm');
const script = fs.readFileSync(path.join(__dirname, '../app/static/answers.js'), 'utf8');
const version = require('node:fs').readFileSync(path.join(__dirname, '../DEPLOYMENT-ID.txt'), 'utf8');
const projectVersion = JSON.parse(version).project_version;
const pending = [];
const elements = Object.fromEntries(['picker', 'topic', 'result', 'source'].map(name =>
  ['answer-' + name, {hidden:true, setAttribute(k,v){this[k]=v;},removeAttribute(k){delete this[k];},
    addEventListener(k,v){this[k]=v;}}]));
const get = id => elements[id];
const source = get('answer-source'), topic = get('answer-topic'), result = get('answer-result');
function fetch(url, options) {
  assert.equal(options.credentials,'omit');
  assert.equal(options.redirect,'error');
  assert.equal(options.headers.Accept,'text/event-stream');
  return new Promise(resolve => pending.push({url,resolve,signal:options.signal}));
}
const window = {fetch,AbortController,addEventListener(k,v){this[k]=v;}};
vm.runInNewContext(script, {document:{getElementById:get,body:{dataset:{projectVersion}}},
  window, fetch, AbortController, clearTimeout, setTimeout});
function choose(key) {
  topic.value = key;
  const done = topic.change();
  const next = pending.shift();
  assert.equal(next.url, '/api/v1/ag-ui/answers/' + key);
  return {...next,done};
}
function response(key, mutate=()=>{}) {
  const ids = {threadId:'meshable-'+key,runId:'id'};
  const answer = {id:key,answer:'Verified '+key,source:'https://meshable.org/docs/messaging',label:'Guide'};
  const events = [{type:'RUN_STARTED',...ids},
    {type:'STATE_SNAPSHOT',snapshot:{answer,projectVersion,flashingEnabled:false}},
    {type:'RUN_FINISHED',...ids}];
  mutate(events);
  return {ok:true, headers:{get:()=> 'text/event-stream; charset=utf-8'},
    text:async()=>events.map(e=>'data: '+JSON.stringify(e)+'\n\n').join('')};
}
(async()=>{
  assert.equal(get('answer-picker').hidden,false);
  const slow = choose('install'), fast = choose('networks');
  assert.equal(slow.signal.aborted,true);
  fast.resolve(response('networks')); await fast.done;
  slow.resolve(response('install')); await slow.done;
  assert.equal(result.textContent,'Verified networks');
  assert.equal(source.href,'/docs/messaging');
  assert.equal(source.hidden,false);
  for(const invalid of [e=>e.pop(),e=>e[2].runId='other',e=>e[1].snapshot.projectVersion='stale',
    e=>e[1].snapshot.flashingEnabled=true,e=>e[1].snapshot.answer.id='other',
    e=>e[1].snapshot.answer.source='https://meshable.org//example.invalid',
    e=>e.push({type:'TOOL_CALL_START'})]){
    const run = choose('build');
    assert.equal(source.hidden,true);
    run.resolve(response('build',invalid)); await run.done;
    assert.match(result.textContent,/Could not verify/);
    assert.equal(source.href,undefined);
  }
  const last = choose('backup'); window.pagehide();
  last.resolve(response('backup')); await last.done;
  assert.equal(result.textContent,'');
  assert.equal(source.hidden,true);
  console.log('Support answer UI passed: matching runs, cancellation, malformed events, version checks and source validation.');
})().catch(e=>{console.error(e);process.exitCode=1;});
