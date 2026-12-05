/* Dependency-free headless checks. Runs production JS in a VM and uses the real mock HTTP API.
 * A small DOM fixture checks generated markup/form values; it does not measure browser layout.
 * Run: node tools/test_web_multi_account.js (Python 3 must be on PATH).
 */
'use strict';
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const net = require('node:net');
const {spawn} = require('node:child_process');
const root = path.resolve(__dirname,'..');
const wait = ms => new Promise(resolve => setTimeout(resolve,ms));
const element = () => ({dataset:{},innerHTML:'',value:'',hidden:false,options:[],
  querySelectorAll:()=>[],querySelector:()=>null});

async function main() {
  const probe = net.createServer();
  await new Promise(resolve => probe.listen(0,'127.0.0.1',resolve));
  const port = probe.address().port;
  await new Promise(resolve => probe.close(resolve));
  const base = `http://127.0.0.1:${port}`;
  const server = spawn(process.env.PYTHON || 'python',[path.join(__dirname,'mock_server.py'),'--port',String(port)],{cwd:root,stdio:'ignore',windowsHide:true});
  server.on('error',e => { throw e; });
  let fixtures = new Map(), controls = [], charts = [];
  const node = key => { if (!fixtures.has(key)) fixtures.set(key,element()); return fixtures.get(key); };
  node('#cfgForm').querySelectorAll = s => s === '[data-k]' ? controls : [];
  const context = vm.createContext({
    console,URL,AbortController,Date,performance,setTimeout,clearTimeout,
    window:{},localStorage:{getItem:()=>null,setItem:()=>{}},
    document:{querySelector:node,querySelectorAll:()=>[]},
    fetch:(url,opts)=> {
      const target = new URL(url,base);
      assert.equal(target.origin,base,'never contact the device or an external host');
      return fetch(target,opts);
    }
  });
  const run = source => vm.runInContext(source,context);
  const runAsync = source => run(`(async()=>{${source}})()`);
  try {
    for (let i=0;;i++) {
      try { await fetch(base+'/api/status'); break; }
      catch (e) { if (i === 99 || server.exitCode !== null) throw e; await wait(50); }
    }
    run(fs.readFileSync(path.join(root,'web/auth.js'),'utf8'));
    run(fs.readFileSync(path.join(root,'web/app.js'),'utf8').replace(/\binit\(\);\s*$/,''));
    run('authLabels();');
    const created = await run("post('/api/password',{}, {'X-New-Password':'mock-pass-123'})");
    context.testSession = created.token;
    run('session=testSession; loggedIn=true;');
    context.captureChart = (el,options) => charts.push({el,options});
    run('chart=captureChart;');
    for (const count of [0,1,3,6]) {
      context.entries = Array.from({length:count},(_,i)=>({provider:i%2 ? 'codex':'claude',label:`Account ${i+1}`,enabled:i!==2,
        mode:i===1 ? 'device':'push',interval_min:5,token:i===0?'test-secret':'',account_id:''}));
      await run("post('/api/config',{accounts:entries,display:{acc_slide:true,acc_slide_sec:12}})");
      await runAsync("S=await get('/api/status'); CFG=await get('/api/config'); draftAccounts=CFG.accounts;");
      run('buildDash(); buildSettings(draftAccounts);');
      const html = node('#accountCards').innerHTML;
      assert.equal((html.match(/<article /g)||[]).length,count);
      assert.equal((node('#provSet').innerHTML.match(/class="card provset"/g)||[]).length,count);
      assert.equal(node('#addAccount').disabled,count===6);
      assert.equal(node('#addProvider').disabled,count===6);
      for (const id of run('accounts().map(a=>a.id)')) assert(html.includes(`id="card-${id}"`));
      if (count) assert(node('#provSet').innerHTML.includes('readonly'));
      controls = [];
      const cfg = JSON.parse(run('JSON.stringify(CFG)'));
      for (let i=0;i<count;i++) for (const [key,value] of Object.entries(cfg.accounts[i])) {
        if (key === 'id' || key === 'provider') continue;
        controls.push({dataset:{k:`accounts.${i}.${key}`},type:typeof value === 'boolean'?'checkbox':typeof value === 'number'?'number':'text',value:String(value),checked:value});
      }
      controls.push({dataset:{k:'display.acc_slide'},type:'checkbox',checked:false},
        {dataset:{k:'display.acc_slide_sec'},type:'number',value:'60'});
      node('#tzSel').value = 'Asia/Ho_Chi_Minh';
      const collected = run('collect()');
      assert.equal(collected.accounts.length,count);
      assert.equal(collected.display.acc_slide_sec,60);
      if (count) assert.equal(collected.accounts[0].token,'********');
      await run("post('/api/config',collect())");
      charts = [];
      await run('loadHist()');
      assert.equal(charts.length,count);
      for (const {options} of charts) {
        assert.equal(options.t1-options.t0,96*900);
        assert(options.pts.length<=96);
      }
      if (count) {
        // A non-default server interval proves the chart reads the response.
        run('H[accounts()[0].id].interval=1800; renderHist(accounts()[0].id);');
        const custom = charts[charts.length-1].options;
        assert.equal(custom.t1-custom.t0,96*1800);
        const before = run('JSON.stringify(collect().accounts[0])');
        await run("post('/api/config',{accounts:collect().accounts.slice().reverse()})");
        const saved = await run("get('/api/config')");
        assert.equal(JSON.stringify(saved.accounts.at(-1).id),JSON.stringify(JSON.parse(before).id));
      }
      console.log(`PASS WebUI templates, full save/masks, history interval and reorder: ${count} accounts`);
    }
    await runAsync("await post('/api/config',{accounts:[{provider:'claude',label:'New'}]}); CFG=await get('/api/config');");
    const only = run('CFG.accounts[0]');
    assert(only.id);
    await run("post('/api/auth/start?account='+CFG.accounts[0].id)");
    await runAsync("await post('/api/config',{accounts:[...CFG.accounts,{provider:'codex'}]}); CFG=await get('/api/config');");
    await assert.rejects(run("post('/api/auth/start?account='+CFG.accounts[1].id)"),e=>e.status===409);
    assert.equal((await run("get('/api/auth/status')")).login.account,only.id);
    await runAsync("await post('/api/auth/cancel'); await post('/api/auth/start?account='+CFG.accounts[1].id)");
    await runAsync("await post('/api/auth/cancel'); await post('/api/config',{accounts:[]})");
    assert.equal((await run("get('/api/status')")).accounts.length,0);
    // Newly created editor entries must omit id rather than sending a temporary/empty id.
    controls=[];
    const draft = run("draftAccounts=[{provider:'claude'}]; collect().accounts[0]");
    assert.equal(Object.hasOwn(draft,'id'),false);
    assert.equal(draft.provider,'claude');
    for (const locale of ['vi','en']) {
      run(`lang='${locale}';`);
      for (const key of ['accounts','add_account','bad_label','acc_slide','acc_slide_sec','login_conflict','cancel_login'])
        assert.notEqual(run(`t('${key}')`),key);
    }
    console.log('PASS generated IDs, new-entry payload, per-account auth 409/cancel, delete-to-zero, VI/EN strings');
  } finally { server.kill(); }
}
main().catch(e=>{console.error(e);process.exitCode=1;});
