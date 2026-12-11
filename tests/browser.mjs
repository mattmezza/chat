import assert from 'node:assert/strict';
import {execFileSync,spawn} from 'node:child_process';
import {existsSync,mkdtempSync,rmSync,writeFileSync} from 'node:fs';
import {once} from 'node:events';
import {tmpdir} from 'node:os';
import {resolve,join} from 'node:path';
import {createServer} from 'node:net';
import {createServer as httpServer, request as httpRequest} from 'node:http';
import {chromium} from 'playwright';

const temp=mkdtempSync(join(tmpdir(),'chat-browser-'));
const app=resolve(process.env.CHAT_TEST_APP||'build/app');
const env={...process.env,BARE_DB:join(temp,'chat.db'),CHAT_UPLOAD_DIR:join(temp,'uploads'),CHAT_BLOB_DIR:join(temp,'objects')};
if ((env.SSC_S3_ONLY ?? env.CHAT_S3_ONLY) === '1') delete env.CHAT_BLOB_DIR;
for (const name of ['BARE_ORIGIN','BARE_HOST','BARE_STANDALONE','CHAT_DEMO','CHAT_OPEN_SIGNUP','CHAT_SSO_KEY','SSC_VIDEOCALLS_URL','SSC_VIDEOCALLS_API_KEY','SSC_VIDEOCALLS_SIGNAL_ORIGIN']) delete env[name];
async function freePort() {
    const bound=createServer().listen(0,'127.0.0.1');
    await once(bound,'listening');
    const {port}=bound.address();
    await new Promise(resolve=>bound.close(resolve));
    return port;
}
const port=await freePort();
const base=`http://127.0.0.1:${port}`;
env.BARE_LISTEN=`127.0.0.1:${port}`;
const defaultVideocalls=resolve('build/videocalls-v020/videocalls-linux-'+(process.arch==='arm64'?'arm64':'amd64'));
const videocalls=process.env.SSC_TEST_VIDEOCALLS || (existsSync(defaultVideocalls) && defaultVideocalls);
let callServer, controlProxy, callServerLog='';
if (videocalls) {
    const callPort=await freePort();
    const callAddress=`127.0.0.1:${callPort}`;
    env.SSC_VIDEOCALLS_URL=`http://${callAddress}`;
    env.SSC_VIDEOCALLS_SIGNAL_ORIGIN=`ws://${callAddress}`;
    env.SSC_VIDEOCALLS_API_KEY='fixture-videocalls-control-key-32-bytes';
    const config=join(temp,'videocalls.json');
    writeFileSync(config,JSON.stringify({
        listen:callAddress, origin:base, insecureLoopback:true, database:join(temp,'videocalls.db'),
        apiKey:env.SSC_VIDEOCALLS_API_KEY, nodeId:'fixture', mediaBind:'127.0.0.1', mediaPublicIp:'127.0.0.1',
        profiles:{fixture:{maxParticipantsPerRoom:24,ingressBudgetMbps:80,egressBudgetMbps:140,packetBudgetPps:45000}},
        nodes:[{id:'fixture',region:'local',profile:'fixture',signalingUrl:env.SSC_VIDEOCALLS_SIGNAL_ORIGIN+'/v1/signal',
            joinSecret:'fixture-videocalls-join-secret-32-bytes'}],
    }));
    callServer=spawn(videocalls,['serve','--config',config]);
    callServer.stderr.on('data',data=>callServerLog+=data);
    const ready=Date.now()+15_000;
    for (;;) {
        const response=await fetch(env.SSC_VIDEOCALLS_URL+'/readyz').catch(()=>null);
        if (response?.ok) break;
        assert.ok(callServer.exitCode==null && Date.now()<ready,callServerLog);
        await new Promise(resolve=>setTimeout(resolve,100));
    }
    if (process.env.SSC_TEST_CALLS_ONLY === '1') {
        const controlOrigin=env.SSC_VIDEOCALLS_URL;
        controlProxy=httpServer(async (input, output)=>{
            // Let a live update see the locally reserved room while Videocalls is still processing it.
            if (input.method==='POST' && input.url==='/v1/rooms')
                await new Promise(resolve=>setTimeout(resolve,700));
            const upstream=httpRequest(new URL(input.url,controlOrigin),{method:input.method,headers:input.headers},
                reply=>{ output.writeHead(reply.statusCode,reply.headers); reply.pipe(output); });
            upstream.on('error',()=>{ output.writeHead(502); output.end(); });
            input.pipe(upstream);
        }).listen(0,'127.0.0.1');
        await once(controlProxy,'listening');
        env.SSC_VIDEOCALLS_URL=`http://127.0.0.1:${controlProxy.address().port}`;
    }
}
execFileSync(app,['migrate','apply'],{env});
const server=spawn(app,['serve'],{env});
let serverLog='';
server.stderr.on('data',data=>serverLog+=data);
const startupWait=new AbortController();
const startup=await Promise.race([
    once(server.stdout,'data').then(([data])=>data.toString()),
    once(server,'exit',{signal:startupWait.signal}).then(([code])=>{
        callServer?.kill('SIGTERM');
        controlProxy?.close();
        return `App exited with status ${code}. ${serverLog}`;
    }),
]);
startupWait.abort();
assert.match(startup,/listening/);
const realScreen=process.env.CHAT_NATIVE_SCREEN==='1';
const browser=await chromium.launch({channel:'chromium',headless:!realScreen,
    args:['--no-sandbox','--use-fake-ui-for-media-stream','--use-fake-device-for-media-stream',
        '--autoplay-policy=no-user-gesture-required','--auto-select-desktop-capture-source=Entire screen']});
const errors=[];
const contexts=[];
const timeout={timeout:15_000};

function displayFixture() {
    navigator.mediaDevices.getDisplayMedia=async()=>{
        const canvas=document.createElement('canvas');
        canvas.width=800;canvas.height=450;
        const context=canvas.getContext('2d');
        let frame=0;
        const timer=setInterval(()=>{
            context.fillStyle='#563b87';context.fillRect(0,0,800,450);
            context.fillStyle='#e5cdf8';context.fillRect((frame++*12)%650,70,150,90);
        },70);
        const stream=canvas.captureStream(15);
        stream.getVideoTracks()[0].addEventListener('ended',()=>clearInterval(timer),{once:true});
        return stream;
    };
}
async function pageFor(viewport={width:1440,height:900},mobile=false) {
    const context=await browser.newContext({viewport,isMobile:mobile,hasTouch:mobile,permissions:['camera','microphone'],acceptDownloads:true});
    contexts.push(context);
    if (!realScreen) await context.addInitScript(displayFixture);
    const page=await context.newPage();
    page.setDefaultTimeout(12_000);
    page.on('pageerror',error=>errors.push(error.message));
    page.on('dialog',dialog=>dialog.accept());
    return page;
}
async function json(page,url,data) {
    return page.evaluate(async([url,data])=>{
        const token=document.querySelector('meta[name=csrf-token]').content;
        const options=data===undefined?undefined:{method:'POST',headers:{'X-CSRF-Token':token,'Content-Type':'application/json'},body:JSON.stringify(data)};
        const response=await fetch(url,options), value=await response.json();
        if(!response.ok) throw Error(`${response.status} ${value.error}`);
        return value;
    },[url,data]);
}
async function register(page,name,email,url='/login') {
    await page.goto(base+url);
    await page.getByLabel('Full name').fill(name);
    const address=page.getByLabel('Email address');
    if (await address.isEditable()) await address.fill(email);
    else assert.equal(await address.inputValue(),email);
    await page.getByLabel('Password').fill('chat-browser-password');
    await page.getByRole('button',{name:'Create account'}).click();
    await page.locator('#composer .cm-content').waitFor(timeout);
    await page.getByRole('heading',{name:'general',exact:true}).waitFor(timeout);
}
const openRole=(page,name)=>page.getByRole('button',{name,exact:true});
const editor=page=>page.locator('#composer .cm-content');
const setBackground=(page,hidden)=>page.evaluate(value=>{
    if (value) {
        Object.defineProperty(document,'hidden',{configurable:true,value:true});
        Object.defineProperty(document,'visibilityState',{configurable:true,value:'hidden'});
    } else {
        delete document.hidden;
        delete document.visibilityState;
    }
    document.dispatchEvent(new Event('visibilitychange'));
},hidden);
const trackNotificationAudio=page=>page.evaluate(()=>{
    const start=OscillatorNode.prototype.start;
    window.fixtureSoundStarts=0;
    OscillatorNode.prototype.start=function (...args) {
        window.fixtureSoundStarts++;
        return start.apply(this,args);
    };
});
async function writeEditor(field,text) {
    await field.press('ControlOrMeta+a');
    if (text) await field.page().keyboard.insertText(text);
    else await field.press('Backspace');
}
const post=async(page,text)=>{
    await writeEditor(editor(page),text);
    await openRole(page,'Send message').click();
};
async function message(page,value) {
    const row=page.locator('#timeline .message[data-message]').filter({hasText:value}).last();
    await row.waitFor(timeout);
    return row;
}
const headerCall=(page,name)=>page.locator('.channel-header').getByRole('button',{name,exact:true});
async function start(page,mode='video',key) {
    const button=headerCall(page,mode==='voice'?'Start audio call':'Start video call');
    if (!await button.isVisible()) await headerCall(page,'Call options').click();
    if (key) await button.press(key);
    else await button.click();
    await page.locator('#meeting[open]').waitFor(timeout);
}
async function joinCall(page) {
    await headerCall(page,'Join call').click();
    await page.locator('#meeting[open]').waitFor(timeout);
}
async function connected(page,count) {
    await page.waitForFunction(n=>document.querySelectorAll('.meeting-tile[data-connection=connected]').length===n,count,timeout);
}

workflows: try {
    const owner=await pageFor(), member=await pageFor(), guest=await pageFor();
    const ownerLive=owner.waitForEvent('websocket',{predicate:socket=>socket.url().endsWith('/live'),...timeout})
        .then(socket=>socket.waitForEvent('framereceived',{predicate:frame=>String(frame.payload).includes('"cursor"'),...timeout}));
    await register(owner,'Browser Owner','owner@example.test');
    const root=await json(owner,'/state');
    const ws=root.workspaces[0].id;
    const channel=(await json(owner,`/w/${ws}/state`)).channels[0].id;
    assert.equal(JSON.parse((await ownerLive).payload).channel,channel);
    const observed=[];
    const logRequest=request=>observed.push(new URL(request.url()));
    owner.on('request',logRequest);
    await new Promise(resolve=>setTimeout(resolve,4800));
    owner.off('request',logRequest);
    assert.ok(!observed.some(url=>url.pathname===`/w/${ws}/changes` || url.searchParams.has('scheduled_for')),
        `Unexpected polling requests: ${observed.join(', ')}`);
    const endpoint=`/w/${ws}/settings`;
    const invite=await json(owner,endpoint+'/invite',{email:'member@example.test',role:'member'});
    const guestInvite=await json(owner,endpoint+'/invite',{email:'guest@example.test',role:'guest',channel});
    await register(member,'Browser Member','member@example.test',invite.url);
    await register(guest,'Browser Guest','guest@example.test',guestInvite.url);
    assert.equal(await guest.getByRole('button',{name:'Create channel',exact:true}).count(),0);
    assert.equal(await owner.locator('#composer .cm-content').evaluate(el=>getComputedStyle(el).fontSize),'16px');

    const commandRoom=`/w/${ws}/c/${channel}`;
    const commandApp=await json(owner,endpoint+'/integration',{kind:'slack-command',name:'Composer fixture',
        channel:0,endpoint:'https://example.test/command',command:'/fixture',command_hint:'[person]'});
    const commandRoute=base+commandRoom+'/command';
    const receiptRoute=base+commandRoom+'/command-replies/'+'f'.repeat(32);
    await owner.route(commandRoute,route=>{
        assert.deepEqual(route.request().postDataJSON(),{text:'/fixture Casey'});
        return route.fulfill({json:{handled:true,text:'Private fixture reply',receipt:'f'.repeat(32)}});
    });
    await owner.route(receiptRoute,route=>route.fulfill({json:{replies:['Delayed fixture reply'],done:true}}));
    await writeEditor(editor(owner),'/fix');
    await owner.getByRole('listbox',{name:'Slash commands'}).getByText('/fixture [person]').waitFor(timeout);
    await editor(owner).press('ArrowDown');
    await editor(owner).press('Enter');
    assert.equal(await owner.locator('#message-body').inputValue(),'/fixture ');
    await owner.keyboard.insertText('Casey');
    await owner.locator('#composer').getByRole('button',{name:'Send message',exact:true}).click();
    const commandReply=owner.locator('#command-reply');
    await commandReply.getByText('Only visible to you').waitFor(timeout);
    await commandReply.getByText(/Delayed fixture reply/).waitFor(timeout);
    assert.match(await commandReply.innerText(),/Private fixture reply/);
    assert.equal(await owner.locator('#message-body').inputValue(),'');
    assert.equal(await member.locator('#command-reply').isVisible(),false);
    await commandReply.getByRole('button',{name:'Dismiss command reply'}).click();
    await owner.unroute(commandRoute);
    await owner.unroute(receiptRoute);
    await json(owner,endpoint+'/integration-toggle',{id:commandApp.id,enabled:false});
    await post(owner,'/fixture keep this draft');
    await owner.getByText('This slash command is unavailable in this conversation.',{exact:true}).waitFor(timeout);
    assert.equal(await owner.locator('#message-body').inputValue(),'/fixture keep this draft');
    assert.equal(await owner.locator('#timeline').getByText('/fixture keep this draft',{exact:true}).count(),0);
    await writeEditor(editor(owner),'');

    const guestSocket=await guest.evaluateHandle(async ([ws,channel])=>{
        const socket=new WebSocket(`ws://${location.host}/w/${ws}/live`);
        await new Promise((resolve,reject)=>{
            socket.addEventListener('open',()=>socket.send(String(channel)),{once:true});
            socket.addEventListener('error',reject,{once:true});
            socket.addEventListener('message',({data})=>{ if (JSON.parse(data).cursor) resolve(); });
        });
        return socket;
    },[ws,channel]);
    await writeEditor(editor(member),'Typing into the conversation');
    await owner.getByText('Browser Member is typing…',{exact:true}).waitFor(timeout);
    await guestSocket.evaluate(socket=>socket.send('t1'));
    await owner.getByText('2 people are typing…',{exact:true}).waitFor(timeout);
    assert.equal(await owner.locator('#conversation-typing').evaluate(node=>node.nextElementSibling.id),'composer');
    await Promise.all([writeEditor(editor(member),''),guestSocket.evaluate(socket=>socket.close())]);
    await owner.locator('#conversation-typing').waitFor({state:'hidden',...timeout});

    if (process.env.SSC_TEST_CALLS_ONLY === '1') {
        await json(owner,`/w/${ws}/account/status`,{status:'Reviewing',emoji:'✍️'});
        await json(owner,`/w/${ws}/account/calls`,{call_mode:'video',call_status:'In a meeting',call_emoji:'🎧'});
        assert.ok(videocalls, 'Set SSC_TEST_VIDEOCALLS to the Videocalls executable');
        const guestRoom=headerCall(guest,'Join call').waitFor({timeout:4000});
        await Promise.all([start(owner,'video','Enter'),guestRoom]);
        assert.equal(await guest.locator('.incoming-call').count(),0);
        assert.equal(await headerCall(guest,'Join call').getAttribute('title'),'Join video call');
        assert.equal(await headerCall(guest,'Start audio call').count(),0);
        const callPath=`/w/${ws}/c/${channel}/meeting/`;
        const room=(await json(owner,callPath+'start',{mode:'video'})).room;
        const info=await json(owner,callPath+'info?room='+room);
        assert.ok(info.thread>0);
        await guest.locator('.call-history').getByText('Video call started',{exact:true}).waitFor(timeout);
        assert.equal(await guest.locator('.call-history [data-room="'+room+'"]').count(),1);
        await guest.context().setOffline(true);
        await guest.waitForFunction(()=>document.querySelector('#call-banner button').disabled);
        assert.equal(await headerCall(guest,'Join call').isDisabled(),true);
        assert.equal(await guest.locator('.call-history-join').isDisabled(),true);
        await guest.context().setOffline(false);
        await guest.waitForFunction(()=>!document.querySelector('#call-banner button').disabled);
        assert.equal(await guest.locator('.call-history-join').isEnabled(),true);
        assert.equal((await json(member,callPath+'start',{mode:'voice'})).room,room);
        await assert.rejects(()=>json(member,callPath+'end',{room}),/403/);
        const privateId=(await json(owner,endpoint+"/channel",{name:"call-private",private:true})).id;
        const privateRoom=(await json(owner,`/w/${ws}/c/${privateId}/meeting/start`,{mode:'voice'})).room;
        await assert.rejects(()=>json(member,`/w/${ws}/c/${privateId}/meeting/join`,{room:privateRoom}),/404/);
        await assert.rejects(()=>json(owner,callPath+'join',{room:privateRoom}),/409/);
        await json(owner,`/w/${ws}/c/${privateId}/meeting/end`,{room:privateRoom});
        await joinCall(member);
        await Promise.all([connected(owner,1),connected(member,1)]);
        await joinCall(guest);
        await Promise.all([connected(owner,2),connected(member,2),connected(guest,2)]);
        await guest.setViewportSize({width:390,height:844});
        const guestCall=guest.locator('#meeting');
        const mobileCamera=guestCall.locator('[data-call=camera]');
        assert.equal(await mobileCamera.textContent(),'Camera');
        assert.equal((await mobileCamera.boundingBox()).height,
            (await guestCall.locator('[data-call=mic]').boundingBox()).height);
        await guestCall.getByRole('button',{name:'More',exact:true}).click();
        await guestCall.getByRole('button',{name:'Devices',exact:true}).click();
        await guestCall.getByLabel('Microphone',{exact:true}).waitFor(timeout);
        await guestCall.getByRole('button',{name:'Minimize call'}).click();
        const touchPreview=guest.locator('.meeting-mini-preview');
        const touchOrigin=await touchPreview.boundingBox();
        const touch=await guest.context().newCDPSession(guest);
        await touch.send('Emulation.setTouchEmulationEnabled',{enabled:true,maxTouchPoints:1});
        const from={x:Math.round(touchOrigin.x+35),y:Math.round(touchOrigin.y+35)};
        await touch.send('Input.dispatchTouchEvent',{type:'touchStart',touchPoints:[from]});
        await touch.send('Input.dispatchTouchEvent',{type:'touchMove',touchPoints:[{x:from.x-80,y:from.y+110}]});
        await touch.send('Input.dispatchTouchEvent',{type:'touchEnd',touchPoints:[]});
        const touchEnd=await touchPreview.boundingBox();
        assert.ok(touchEnd.x<touchOrigin.x-50 && touchEnd.y>touchOrigin.y+80);
        await guest.locator('#meeting-mini [data-call=restore]').click();
        const ownerCall=owner.locator('#meeting'), memberCall=member.locator('#meeting');
        const microphone=ownerCall.locator('[data-call=mic]');
        await ownerCall.locator('#meeting-title').focus();
        await owner.keyboard.press('Space');
        await owner.waitForFunction(()=>document.querySelector('#meeting [data-call=mic]').getAttribute('aria-pressed')==='false',null,timeout);
        await owner.keyboard.down('Space');
        await owner.waitForFunction(()=>document.querySelector('#meeting [data-call=mic]').getAttribute('aria-pressed')==='true',null,timeout);
        await owner.keyboard.up('Space');
        await owner.waitForFunction(()=>document.querySelector('#meeting [data-call=mic]').getAttribute('aria-pressed')==='false',null,timeout);
        await microphone.click();
        await ownerCall.locator('#meeting-title').focus();
        await owner.keyboard.down('Space');
        await owner.waitForFunction(()=>document.querySelector('#meeting [data-call=mic]').getAttribute('aria-pressed')==='false',null,timeout);
        await owner.keyboard.up('Space');
        await owner.waitForFunction(()=>document.querySelector('#meeting [data-call=mic]').getAttribute('aria-pressed')==='true',null,timeout);
        await ownerCall.getByRole('button',{name:'Devices',exact:true}).click();
        await ownerCall.getByLabel('Microphone',{exact:true}).waitFor(timeout);
        const cameraDevices=ownerCall.getByLabel('Camera',{exact:true});
        await cameraDevices.waitFor(timeout);
        await ownerCall.getByLabel('Speakers',{exact:true}).waitFor(timeout);
        const cameraId=await cameraDevices.locator('option[value]:not([value=""])').first().getAttribute('value');
        await cameraDevices.selectOption(cameraId);
        const background=ownerCall.getByLabel('Camera background');
        await Promise.all([
            owner.waitForResponse(response=>response.ok() &&
                new URL(response.url()).pathname.endsWith('/tfjs-backend-wasm-simd.wasm')),
            background.selectOption('portrait'),
        ]);
        for (const effect of ['portrait','off','standard']) {
            if (effect!=='portrait') await background.selectOption(effect);
            await owner.waitForFunction(expected=>{
                const control=document.querySelector('[data-camera-background]');
                return !control.disabled && control.value===expected;
            },effect,{timeout:30000});
        }
        await ownerCall.getByRole('button',{name:'Camera off',exact:true}).click();
        await ownerCall.getByRole('button',{name:'Camera on',exact:true}).click();
        await ownerCall.getByRole('button',{name:'Chat',exact:true}).click();
        await memberCall.getByRole('button',{name:'Chat',exact:true}).click();
        await writeEditor(ownerCall.getByRole('textbox',{name:'Message the call in #general'}),'Notes from the call');
        await ownerCall.getByRole('button',{name:'Send message',exact:true}).click();
        await memberCall.locator('.meeting-chat-feed').getByText('Notes from the call',{exact:true}).waitFor(timeout);
        await ownerCall.getByRole('button',{name:'Minimize call'}).click();
        await owner.locator('#meeting-mini').getByRole('button',{name:/Return to call/}).waitFor(timeout);
        await owner.locator('#meeting').waitFor({state:'hidden',...timeout});
        await owner.waitForFunction(()=>document.querySelector('#meeting-mini video')?.videoWidth>0,null,timeout);
        await owner.locator('#profile-toggle .avatar-status-badge[title="In a meeting"]').waitFor(timeout);
        const preview=owner.locator('.meeting-mini-preview');
        const origin=await preview.boundingBox();
        await owner.mouse.move(origin.x+25,origin.y+20);
        await owner.mouse.down();
        await owner.mouse.move(origin.x-110,origin.y+95,{steps:5});
        await owner.mouse.up();
        const moved=await preview.boundingBox();
        assert.ok(moved.x<origin.x-80 && moved.y>origin.y+45);
        await owner.getByRole('button',{name:'People',exact:true}).click();
        await owner.locator('#panel-page').getByRole('heading',{name:'People',exact:true}).waitFor(timeout);
        const name=owner.locator('.directory-card .people-row b').first();
        await name.waitFor(timeout);
        assert.equal(await name.evaluate(el=>getComputedStyle(el).fontSize),'17px');
        await writeEditor(memberCall.getByRole('textbox',{name:'Message the call in #general'}),'Still connected while minimized');
        await memberCall.getByRole('button',{name:'Send message',exact:true}).click();
        await owner.locator('#meeting-mini').getByRole('button',{name:/Return to call/}).click();
        await ownerCall.locator('.meeting-chat-feed').getByText('Still connected while minimized',{exact:true}).waitFor(timeout);
        await ownerCall.getByRole('button',{name:'Close call chat'}).click();
        await member.waitForFunction(()=>[...document.querySelectorAll('.meeting-tile[data-connection=connected] video')].some(video=>video.videoWidth>0),{},{timeout:15_000});
        await owner.locator('#meeting').getByRole('button',{name:'Share screen',exact:true}).click();
        await member.waitForFunction(()=>document.querySelector('#screen-video')?.videoWidth>0,{},timeout);
        await memberCall.getByRole('button',{name:'Minimize call'}).click();
        await member.waitForFunction(()=>document.querySelector('#meeting-mini[data-screen=true] video')?.videoWidth>0,null,timeout);
        await member.locator('#meeting-mini [data-call=restore]').click();
        await owner.locator('#meeting').getByRole('button',{name:'Annotate',exact:true}).click();
        const canvas=owner.locator('#screen-canvas');
        const drawn=await canvas.boundingBox();
        await owner.mouse.move(drawn.x+drawn.width*.35,drawn.y+drawn.height*.35);
        await owner.mouse.down();
        for (let i=0;i<5;i++) {
            await owner.waitForTimeout(50);
            await owner.mouse.move(drawn.x+drawn.width*(.4+i*.04),drawn.y+drawn.height*.50);
        }
        await owner.mouse.up();
        await member.waitForFunction(()=>{
            const canvas=document.querySelector('#screen-canvas');
            return canvas && canvas.getContext('2d').getImageData(0,0,canvas.width,canvas.height).data.some((value,index)=>index%4===3&&value);
        },{},timeout);
        if (info.recordings) {
            await ownerCall.getByRole('button',{name:'Record',exact:true}).click();
            await member.waitForFunction(()=>document.querySelector('#recording-status')?.textContent.includes('Browser Owner'),null,timeout);
            await assert.rejects(()=>json(member,callPath+'record',{room}),/409/);
            await owner.waitForTimeout(1100);
            const uploadResponse=owner.waitForResponse((response)=>new URL(response.url()).searchParams.get('recording')===room);
            await ownerCall.getByRole('button',{name:'Stop recording',exact:true}).click();
            await owner.getByText('Meeting recording saved.',{exact:true}).waitFor(timeout);
            const original=await uploadResponse, request=original.request(), headers=request.headers();
            await ownerCall.getByRole('button',{name:'Chat',exact:true}).click();
            const feed=ownerCall.locator('.meeting-chat-feed');
            const source=await feed.locator('video').getAttribute('src');
            const downloaded=await owner.request.get(base+source);
            assert.equal(downloaded.status(),200);
            const replayUrl=new URL(request.url());
            replayUrl.searchParams.set('name',await feed.locator('.file-card strong').textContent());
            replayUrl.searchParams.set('caption','Meeting recording');
            const replay=await owner.request.post(replayUrl.href,{data:await downloaded.body(),headers:{
                Origin:base, 'Content-Type':downloaded.headers()['content-type'], 'X-CSRF-Token':headers['x-csrf-token'],
                'X-Recording-Ticket':headers['x-recording-ticket'],
            }});
            assert.equal(replay.status(),201,await replay.text());
            assert.deepEqual(await replay.json(),await original.json());
            await ownerCall.getByRole('button',{name:'Close call chat'}).click();
        } else {
            await ownerCall.locator('[data-call=record]').waitFor({state:'hidden',...timeout});
            await assert.rejects(()=>json(owner,callPath+'record',{room}),/403/);
        }
        await owner.locator('#meeting').getByRole('button',{name:/Remove Browser Guest from call/}).click();
        await guest.locator('#meeting').waitFor({state:'hidden',timeout:15_000});
        await assert.rejects(()=>json(guest,callPath+'join',{room}),/403/);
        await owner.locator('#meeting').getByRole('button',{name:'End for everyone',exact:true}).click();
        await member.locator('#meeting').waitFor({state:'hidden',timeout:15_000});
        await owner.locator(`#sidebar-groups [data-channel="${channel}"]`).click();
        await owner.locator('.call-history').getByText('Video call ended',{exact:true}).waitFor(timeout);
        await owner.locator('#profile-toggle .avatar-status-badge[title="Reviewing"]').waitFor(timeout);
        assert.equal(await owner.locator('.call-history [data-room="'+room+'"]').count(),0);
        const endedCall=owner.locator('.call-history').filter({hasText:'Video call ended'});
        await endedCall.hover();
        await endedCall.getByRole('button',{name:'More message actions'}).click();
        await endedCall.getByRole('button',{name:'Save message'}).waitFor(timeout);
        assert.equal(await endedCall.getByRole('button',{name:'Edit message'}).count(),0);
        await owner.keyboard.press('Escape');
        await owner.locator('.call-history').getByRole('button',{name:/reply|replies/}).click();
        await owner.locator('#thread-timeline').getByText('Notes from the call',{exact:true}).waitFor(timeout);
        await owner.locator('#thread-timeline').getByText('Still connected while minimized',{exact:true}).waitFor(timeout);
        if (info.recordings) {
            const thread=owner.locator('#thread-timeline');
            await thread.getByText('Call recording',{exact:true}).waitFor(timeout);
            const source=await thread.locator('video').getAttribute('src');
            const recorded=await owner.request.get(base+source,{headers:{Range:'bytes=0-63'}});
            assert.equal(recorded.status(),206);
            assert.equal((await recorded.body()).length,64);
        }


        const memberId=(await json(member,'/state')).me.id;
        const dm=(await json(owner,endpoint+'/dm',{user:memberId})).id;
        await owner.goto(base+`/?w=${ws}&c=${dm}`);
        await member.goto(base+`/?w=${ws}&c=${channel}`);
        await owner.getByRole('heading',{name:'Browser Member',level:1,exact:true}).waitFor(timeout);
        await member.getByRole('heading',{name:'general',level:1,exact:true}).waitFor(timeout);
        await trackNotificationAudio(member);
        await editor(member).click();
        await owner.setViewportSize({width:390,height:844});
        const details=owner.getByRole('button',{name:'Close details',exact:true});
        if (await details.isVisible()) await details.click();
        await start(owner,'voice');
        await owner.setViewportSize({width:1440,height:900});
        const invitePopup=member.locator('.incoming-call');
        await invitePopup.getByRole('heading',{name:'Browser Owner'}).waitFor(timeout);
        await invitePopup.getByText('Incoming audio call').waitFor(timeout);
        await member.waitForFunction(()=>window.fixtureSoundStarts>=4,null,timeout);
        await invitePopup.getByRole('button',{name:'Accept'}).click();
        await Promise.all([connected(owner,1),connected(member,1)]);
        assert.equal(await invitePopup.count(),0);
        assert.equal(new URL(member.url()).pathname.endsWith('/channel/'+channel+'-general'),true);
        await member.waitForFunction(()=>[...document.querySelectorAll('.meeting-tile[data-connection=connected] video')]
            .some(video=>video.srcObject?.getAudioTracks().some(track=>!track.muted)),null,timeout);
        const releaseDeviceList=await owner.evaluateHandle(()=>{
            const media=navigator.mediaDevices;
            const enumerate=media.enumerateDevices;
            let release;
            const pending=new Promise(resolve=>{release=resolve;});
            media.enumerateDevices=async function () {
                await pending;
                return enumerate.call(this);
            };
            return ()=>{
                delete media.enumerateDevices;
                release();
            };
        });
        try {
            await ownerCall.getByRole('button',{name:'Devices',exact:true}).click();
            await ownerCall.getByRole('status').filter({hasText:'Looking up audio and video devices…'}).waitFor(timeout);
            assert.equal(await cameraDevices.isDisabled(),true);
            assert.equal(await cameraDevices.getAttribute('aria-busy'),'true');
            assert.deepEqual(await cameraDevices.locator('option').allTextContents(),['Loading devices…']);
            assert.equal(await background.inputValue(),'standard');
        } finally {
            await releaseDeviceList.evaluate(release=>release());
            await releaseDeviceList.dispose();
        }
        await owner.waitForFunction(expected=>{
            const camera=document.querySelector('#meeting [data-device=videoinput]');
            return camera && !camera.disabled && camera.value===expected;
        },cameraId,timeout);
        assert.equal(await cameraDevices.inputValue(),cameraId);
        assert.equal(await ownerCall.getByRole('button',{name:'Camera on',exact:true}).count(),1);
        await memberCall.getByRole('button',{name:'Devices',exact:true}).click();
        assert.equal(await memberCall.getByLabel('Camera background').inputValue(),'off');
        await microphone.click();
        await owner.waitForFunction(()=>document.querySelector('#meeting [data-call=mic]').getAttribute('aria-pressed')==='false',null,timeout);
        const ownerLeft=owner.waitForResponse(response=>response.url().endsWith('/meeting/leave'),timeout);
        await owner.locator('#meeting').getByRole('button',{name:'Leave',exact:true}).click();
        const left=await ownerLeft;
        assert.equal(left.status(),200,await left.text());
        const memberLeft=member.waitForResponse(response=>response.url().endsWith('/meeting/leave'),timeout);
        await member.locator('#meeting').getByRole('button',{name:'Leave',exact:true}).click();
        const response=await memberLeft;
        assert.equal(response.status(),200,await response.text());
        await member.locator('#meeting').waitFor({state:'hidden',...timeout});
        await owner.locator('.call-history').getByText('Voice call ended',{exact:true}).waitFor(timeout);
        assert.equal(await owner.locator('.call-history [data-do=join-history-call]').count(),0);

        await owner.goto(base+`/?w=${ws}&c=${channel}`);
        await member.goto(base+`/?w=${ws}&c=${channel}`);
        await owner.getByRole('heading',{name:'general',level:1,exact:true}).waitFor(timeout);
        await member.getByRole('heading',{name:'general',level:1,exact:true}).waitFor(timeout);
        await start(owner,'video'); await joinCall(member);
        await Promise.all([connected(owner,1),connected(member,1)]);
        assert.equal(await microphone.getAttribute('aria-pressed'),'false');
        assert.equal(await memberCall.locator('[data-call=mic]').getAttribute('aria-pressed'),'true');
        await member.waitForFunction(()=>[...document.querySelectorAll('.meeting-tile[data-connection=connected] video')]
            .some(video=>video.videoWidth>0),null,timeout);
        await ownerCall.getByRole('button',{name:'Devices',exact:true}).click();
        assert.equal(await background.inputValue(),'standard');
        await ownerCall.getByRole('button',{name:'End for everyone',exact:true}).click();
        await memberCall.waitFor({state:'hidden',...timeout});
        const teammate=await pageFor({width:390,height:844},true);
        const teammateInvite=await json(owner,endpoint+'/invite',{email:'teammate@example.test',role:'member'});
        await register(teammate,'Browser Teammate','teammate@example.test',teammateInvite.url);
        const teammateId=(await json(teammate,'/state')).me.id;
        const group=(await json(owner,`/w/${ws}/direct-messages/send`,{
            users:[memberId,teammateId],body:'Call me from the group chat',nonce:'call-popup-group',
        })).id;
        await owner.goto(base+`/?w=${ws}&c=${group}`);
        await message(owner,'Call me from the group chat');
        await start(owner,'voice');
        await invitePopup.getByText('Group chat',{exact:true}).waitFor(timeout);
        const teammatePopup=teammate.locator('.incoming-call');
        await teammatePopup.getByRole('heading',{name:'Browser Owner'}).waitFor(timeout);
        await teammatePopup.getByRole('button',{name:'Ignore'}).click();
        await teammatePopup.waitFor({state:'detached',...timeout});
        await invitePopup.getByRole('button',{name:'Reject'}).click();
        await ownerCall.getByText('Browser Member declined your call.').waitFor(timeout);
        assert.equal((await json(member,`/w/${ws}/state`)).incoming_calls.length,0);
        assert.equal((await json(teammate,`/w/${ws}/state`)).incoming_calls.length,1);
        assert.equal(await teammatePopup.count(),0);
        await ownerCall.getByRole('button',{name:'End for everyone',exact:true}).click();
        await ownerCall.waitFor({state:'hidden',...timeout});
        const account=(await json(member,`/w/${ws}/state`)).me;
        assert.equal(account.incoming_calls,1);
        assert.equal(account.call_sound,'orbit');
        await json(member,`/w/${ws}/account/calls`,{incoming_calls:false,call_sound:'relay'});
        await start(owner,'voice');
        await teammatePopup.getByRole('heading',{name:'Browser Owner'}).waitFor(timeout);
        assert.equal((await json(member,`/w/${ws}/state`)).incoming_calls.length,0);
        assert.equal(await invitePopup.count(),0);
        await ownerCall.getByRole('button',{name:'End for everyone',exact:true}).click();
        await teammatePopup.waitFor({state:'detached',...timeout});
        console.log('Videocalls authorization, three-person video, minimized call, chat history, space controls, annotation, recording policy, removal, and one-to-one audio passed');
        assert.deepEqual(errors, []);
        break workflows;
    }

    let loadEmpty;
    const emptyRequest=new Promise(resolve=>loadEmpty=resolve);
    const generalUrl=owner.url();
    const emptyChannel=(await json(owner,endpoint+'/channel',{name:'empty-browser'})).id;
    await owner.route(url=>url.pathname===`/w/${ws}/c/${emptyChannel}/timeline`,async route=>{
        await emptyRequest;
        await route.continue();
    },{times:1});
    const center=async locator=>{
        const {x,y,width,height}=await locator.boundingBox();
        return [x+width/2,y+height/2];
    };
    await owner.goto(base+`/app/${root.workspaces[0].url_key}/channel/${emptyChannel}-empty-browser`);
    const loadingMessages=owner.getByRole('status').filter({hasText:'Loading messages…'});
    await loadingMessages.waitFor(timeout);
    const loadingCenter=await center(loadingMessages);
    loadEmpty();
    const emptyMessages=owner.locator('#timeline .empty-thread');
    await emptyMessages.getByRole('heading',{name:'A new conversation'}).waitFor(timeout);
    const emptyCenter=await center(emptyMessages);
    assert.ok(loadingCenter.every((coordinate,index)=>Math.abs(coordinate-emptyCenter[index])<=1));
    await owner.goto(generalUrl);

    // A proxy blocking the upgrade still delivers updates over HTTP until the socket reconnects.
    const fallback=await owner.context().newPage();
    await fallback.addInitScript(()=>Object.defineProperty(document,'hidden',{configurable:true,value:true}));
    let blockSocket=true;
    await fallback.routeWebSocket(`**/w/${ws}/live`,route=>{
        if (blockSocket) route.close({code:1013});
        else route.connectToServer();
    });
    const fallbackPath=response=>new URL(response.url()).pathname===`/w/${ws}/changes`;
    const recovery=fallback.waitForResponse(fallbackPath,timeout);
    await fallback.goto(owner.url());
    assert.equal((await recovery).status(),200);
    blockSocket=false;
    const restored=fallback.waitForEvent('websocket',{predicate:socket=>socket.url().endsWith('/live'),...timeout})
        .then(socket=>socket.waitForEvent('framereceived',{predicate:frame=>String(frame.payload).includes('"cursor"'),...timeout}));
    assert.equal(JSON.parse((await restored).payload).channel,channel);
    await fallback.close();

    // A hidden tab receives messages on the socket and leaves them unread until it is visible.
    const backgroundPolls=[];
    const trackBackground=request=>{
        if (new URL(request.url()).pathname===`/w/${ws}/changes`) backgroundPolls.push(request.url());
    };
    member.on('request',trackBackground);
    await setBackground(member,true);
    await json(owner,`/w/${ws}/c/${channel}/messages/send`,{body:'@Browser Member Background conversation fixture'});
    await message(member,'Background conversation fixture');
    assert.ok((await json(member,`/w/${ws}/state`)).channels.find(row=>row.id===channel).unread);
    assert.deepEqual(backgroundPolls,[]);
    assert.ok((await json(member,'/activity?unread=1')).some(row=>row.preview.includes('Background conversation fixture')));
    await setBackground(member,false);
    await member.waitForFunction(async()=>{
        const rows=await (await fetch('/activity?unread=1')).json();
        return !rows.some(row=>row.preview.includes('Background conversation fixture'));
    },null,timeout);
    member.off('request',trackBackground);

    const sidebar=owner.getByRole('separator',{name:'Resize channel sidebar'});
    const drawer=owner.getByRole('separator',{name:'Resize details panel'});
    const panelWidth=async(handle)=>Number(await handle.getAttribute('aria-valuenow'));
    const beforeSide=await panelWidth(sidebar), beforeDrawer=await panelWidth(drawer);
    const handle=await sidebar.boundingBox();
    await owner.mouse.move(handle.x+handle.width/2,handle.y+180);
    await owner.mouse.down();
    await owner.mouse.move(handle.x+handle.width/2+38,handle.y+180,{steps:4});
    await owner.mouse.up();
    await drawer.focus();
    await owner.keyboard.press('Shift+ArrowLeft');
    assert.equal(await panelWidth(sidebar),beforeSide+38);
    assert.equal(await panelWidth(drawer),beforeDrawer+32);
    await owner.reload();
    await owner.getByRole('heading',{name:'general',level:1}).waitFor(timeout);
    assert.equal(await panelWidth(sidebar),beforeSide+38);
    assert.equal(await panelWidth(drawer),beforeDrawer+32);

    const shortcut=owner.getByRole('button',{name:'Send messages with Enter',exact:true});
    const shortcutState=pressed=>owner.locator(`.composer-hint[aria-pressed=${pressed}]:not([aria-busy])`);
    await shortcutState(true).waitFor(timeout);
    assert.equal((await shortcut.textContent()).trim(),'Shift + Enter for a new line');
    const originalAdvanced=(await json(owner,`/w/${ws}/state`)).me;
    await shortcut.press('Space');
    await shortcutState(false).waitFor(timeout);
    assert.ok(await shortcut.evaluate(button=>button===document.activeElement));
    assert.match(await shortcut.textContent(),/Ctrl\s*\+\s*Enter to send/);
    const changedAdvanced=(await json(owner,`/w/${ws}/state`)).me;
    assert.equal(changedAdvanced.send_enter,0);
    assert.equal(changedAdvanced.format_toolbar!==0,originalAdvanced.format_toolbar!==0);
    assert.equal(changedAdvanced.timezone_warning!==0,originalAdvanced.timezone_warning!==0);
    await owner.reload();
    await shortcutState(false).waitFor(timeout);
    const shortcutEditor=editor(owner);
    const shortcutBody=owner.locator('#message-body');
    await writeEditor(shortcutEditor,'Modifier shortcut begins here');
    await shortcutEditor.press('Enter');
    await owner.keyboard.insertText('and submits both lines');
    assert.equal(await shortcutBody.inputValue(),'Modifier shortcut begins here\nand submits both lines');
    await shortcutEditor.press('ControlOrMeta+Enter');
    await message(owner,'Modifier shortcut begins here');
    await shortcut.press('Enter');
    await shortcutState(true).waitFor(timeout);
    await writeEditor(shortcutEditor,'Pending composition');
    await shortcutEditor.dispatchEvent('keydown',{key:'Enter',isComposing:true});
    await shortcutEditor.dispatchEvent('keydown',{key:'Enter',keyCode:229});
    assert.match(await shortcutBody.inputValue(),/^Pending composition\n*$/);
    await writeEditor(shortcutEditor,'Enter shortcut begins here');
    await shortcutEditor.press('Shift+Enter');
    await owner.keyboard.insertText('and submits all lines');
    assert.equal(await shortcutBody.inputValue(),'Enter shortcut begins here\nand submits all lines');
    await shortcutEditor.press('Enter');
    await message(owner,'Enter shortcut begins here');

    const sendRoute=`**/w/${ws}/c/${channel}/messages/send`;
    let breakSend, allowRetry;
    await owner.route(sendRoute,async route=>{
        await new Promise(resolve=>{ breakSend=resolve; });
        await route.abort('failed');
    },{times:1});
    await post(owner,'Retry this **optimistic** send');
    const pending=owner.locator('#timeline .message-page [data-pending-message]').filter({hasText:'Retry this optimistic send'});
    await pending.getByText('Sending…').waitFor(timeout);
    assert.equal(await pending.locator('.message-body strong').textContent(),'optimistic');
    assert.equal(await pending.locator('.message-byline time').count(),1);
    assert.equal(await owner.locator('#message-body').inputValue(),'');
    await owner.waitForFunction(()=>!!document.querySelector('[data-pending-message]'),null,timeout);
    while (!breakSend) await new Promise(resolve=>setTimeout(resolve,10));
    breakSend();
    await pending.getByText('Failed to send').waitFor(timeout);
    await owner.reload();
    await pending.getByText('Failed to send').waitFor(timeout);
    const sendRecovery=pending.getByRole('group',{name:'Message delivery actions'});
    assert.equal(await sendRecovery.getByRole('button',{name:'Discard'}).isVisible(),true);
    await owner.route(sendRoute,async route=>{
        await new Promise(resolve=>{ allowRetry=resolve; });
        await route.continue();
    },{times:1});
    await sendRecovery.getByRole('button',{name:'Retry'}).click();
    await pending.getByText('Sending…').waitFor(timeout);
    while (!allowRetry) await new Promise(resolve=>setTimeout(resolve,10));
    allowRetry();
    await message(owner,'Retry this optimistic send');
    await pending.waitFor({state:'detached',...timeout});
    assert.equal(await owner.locator('#timeline [data-message]').filter({hasText:'Retry this optimistic send'}).count(),1);

    const compose=editor(owner), source=owner.locator('#message-body');
    await writeEditor(compose,'selected text');
    await compose.press('ControlOrMeta+a');
    await owner.locator('#composer').getByRole('button',{name:'Bold',exact:true}).click();
    assert.equal(await source.inputValue(),'**selected text**');
    assert.equal(await compose.textContent(),'selected text');
    assert.equal(await compose.locator('.markup-bold').textContent(),'selected text');
    await compose.press('Control+b');
    assert.equal(await source.inputValue(),'selected text');
    await compose.press('Control+b');
    assert.equal(await compose.textContent(),'selected text');
    assert.equal(await source.inputValue(),'**selected text**');
    await compose.press('ControlOrMeta+a');
    await compose.press('Backspace');
    await compose.pressSequentially('`code` and **options** afterward.');
    assert.equal(await source.inputValue(),'`code` and **options** afterward.');
    assert.equal(await compose.textContent(),'code and options afterward.');
    for (let i = 0; i < ' afterward.'.length; i++) await compose.press('ArrowLeft');
    for (let i = 0; i < 'options'.length; i++) await compose.press('Shift+ArrowLeft');
    const highlighted = await owner.evaluate(()=>window.getSelection().toString());
    assert.ok(highlighted.length && 'options'.endsWith(highlighted));
    const remaining = 'options'.slice(0,'options'.length-highlighted.length);
    await compose.press('Control+b');
    assert.equal(await source.inputValue(),'`code` and '+(remaining ? '**'+remaining+'**' : '')+highlighted+' afterward.');
    assert.equal(await compose.textContent(),'code and options afterward.');
    for (const [button, markers, typed] of [
        ['Bold','****','**entry**'],
        ['Italic','__','_entry_'],
        ['Strikethrough','~~~~','~~entry~~'],
        ['Add a link','[]()','[entry]()'],
        ['Bulleted list','- ','- entry'],
        ['Numbered list','1. ','1. entry'],
        ['Inline code','``','`entry`'],
        ['Code block','```\n\n```','```\nentry\n```'],
    ]) {
        await writeEditor(compose,'');
        await owner.locator('#composer').getByRole('button',{name:button,exact:true}).click();
        assert.equal(await source.inputValue(),markers,button);
        await owner.keyboard.insertText('entry');
        assert.equal(await source.inputValue(),typed,button);
    }
    await writeEditor(compose,'```json');
    await compose.press('End');
    await compose.press('Enter');
    assert.equal(await source.inputValue(),'```json\n');
    await owner.keyboard.insertText('{"inline":false}');
    assert.ok(!(await compose.textContent()).includes('json'));
    await compose.press('Enter');
    await owner.keyboard.insertText('```');
    assert.equal(await source.inputValue(),'```json\n{"inline":false}\n```');
    assert.ok(!(await compose.textContent()).includes('```'));
    assert.ok(!(await compose.textContent()).includes('json'));
    await writeEditor(compose,'1. First');
    await compose.press('End');
    await compose.press('Shift+Enter');
    assert.equal(await source.inputValue(),'1. First\n2. ');
    await writeEditor(compose,'10. First\n  1. Child\n    1. Grandchild');
    await compose.press('ControlOrMeta+End');
    assert.deepEqual(await compose.locator('.markup-list-marker').allTextContents(),['10.','1.','1.']);
    await compose.press('Shift+Enter');
    assert.equal(await source.inputValue(),'10. First\n  1. Child\n    1. Grandchild\n    2. ');
    await compose.press('Shift+Enter');
    assert.equal(await source.inputValue(),'10. First\n  1. Child\n    1. Grandchild\n  2. ');
    await compose.press('Shift+Enter');
    assert.equal(await source.inputValue(),'10. First\n  1. Child\n    1. Grandchild\n11. ');
    await writeEditor(compose,'- First\n  - Child\n  - Another\n- Second');
    await compose.press('ControlOrMeta+a');
    await owner.locator('#composer').getByRole('button',{name:'Numbered list',exact:true}).click();
    assert.equal(await source.inputValue(),'1. First\n  1. Child\n  2. Another\n2. Second');
    await writeEditor(compose,'- Parent\n  3. Child\n     - Grandchild');
    await compose.press('End');
    await compose.press('Shift+Enter');
    assert.equal(await source.inputValue(),'- Parent\n  3. Child\n     - Grandchild\n     - ');
    let finishNested;
    const pendingNested=new Promise(resolve=>finishNested=resolve);
    await owner.route('**/messages/send',async route=>{
        await pendingNested;
        await route.continue();
    },{times:1});
    await writeEditor(compose,'Nested lists\n\n- Parent\n\n  3. Child\n     - Grandchild\n- Sibling\n\n10. Root\n  1. Child\n    1. Deep\n  2. Next\n11. Sibling');
    await openRole(owner,'Send message').click();
    const nested='ul > li > ol[start="3"] > li > ul > li';
    const deep='.message-body > ol[start="10"] > li > ol > li > ol > li';
    try {
        await owner.locator('#timeline [data-pending-message] '+nested).getByText('Grandchild',{exact:true}).waitFor(timeout);
        assert.equal(await owner.locator('#timeline [data-pending-message] '+deep).textContent(),'Deep');
    } finally {
        finishNested();
    }
    const nestedLists=await message(owner,'Nested lists');
    assert.equal(await nestedLists.locator(nested).textContent(),'Grandchild');
    assert.equal(await nestedLists.locator('.message-body > ul > li').count(),2);
    assert.equal(await nestedLists.locator(deep).textContent(),'Deep');
    assert.equal(await nestedLists.locator('.message-body > ol > li').count(),2);
    assert.equal(await nestedLists.locator('.message-body > ol > li > ol > li').count(),2);
    await writeEditor(compose,'Composer formats\n\n- **Bold item**\n- Second item\n\n3. Third item\n4. Fourth item\n\n```json\n{"ready":true}\n```');
    assert.ok(!(await compose.textContent()).includes('```'));
    await compose.locator('.hljs-attr').getByText('"ready"',{exact:true}).waitFor(timeout);
    await openRole(owner,'Send message').click();
    const formats=await message(owner,'Composer formats');
    assert.equal(await formats.locator('ul > li > strong').textContent(),'Bold item');
    assert.equal(await formats.locator('ol').getAttribute('start'),'3');
    await formats.locator('pre code[data-language=json] .hljs-literal').getByText('true',{exact:true}).waitFor(timeout);

    await post(owner,'Browser message **bold text**');
    const row=await message(owner,'Browser message');
    assert.equal(await row.locator('strong').textContent(),'bold text');
    await openRole(owner,'Add emoji').click();
    const picker=owner.getByRole('dialog',{name:'Insert emoji'});
    await picker.getByRole('button',{name:'Food & Drink',exact:true}).click();
    await picker.getByRole('button',{name:'red apple',exact:true}).waitFor(timeout);
    await picker.getByRole('combobox',{name:'Skin tone'}).selectOption('3');
    await picker.getByRole('searchbox',{name:'Search emoji'}).fill(':thumbsup:');
    await picker.getByRole('button',{name:'thumbs up',exact:true}).waitFor(timeout);
    if (process.env.CHAT_SCREENSHOTS) await owner.screenshot({path:'build/chat-emoji-picker.png'});
    await owner.keyboard.press('ArrowDown');
    await owner.keyboard.press('Enter');
    assert.equal(await owner.locator('#message-body').inputValue(),'👍🏽');
    await writeEditor(editor(owner),'');
    await row.hover();
    const quick=row.locator('.quick-reactions').getByRole('button',{name:'✅',exact:true});
    const mutationURL='**/messages/reaction', emoji='✅';
    let releaseReaction;
    const release=new Promise(resolve=>{ releaseReaction=resolve; });
    await owner.route(mutationURL,async route=>{ await release; await route.continue(); },{times:1});
    const response=owner.waitForResponse(response=>response.url().endsWith('/messages/reaction'));
    await quick.click();
    const badge=row.locator('.reaction[data-emoji="✅"]');
    await badge.getByText('1',{exact:true}).waitFor(timeout);
    assert.equal(await quick.getAttribute('aria-pressed'),'true');
    releaseReaction();
    await response;
    const url=await row.getAttribute('data-reaction-scope')+'/messages/reaction';
    await json(member,url,{id:Number(await row.getAttribute('data-message')),emoji,reacted:true});
    await badge.getByText('2',{exact:true}).waitFor(timeout);
    await badge.hover();
    await owner.locator('.reaction-people:popover-open').getByText('Browser Owner',{exact:true}).waitFor(timeout);
    await owner.locator('.reaction-people:popover-open').getByText('Browser Member',{exact:true}).waitFor(timeout);
    let releaseRemoval;
    const removal=new Promise(resolve=>{ releaseRemoval=resolve; });
    await owner.route(mutationURL,async route=>{ await removal; await route.abort(); },{times:1});
    await badge.click();
    await badge.getByText('1',{exact:true}).waitFor(timeout);
    assert.equal(await badge.getAttribute('aria-pressed'),'false');
    releaseRemoval();
    await badge.getByText('2',{exact:true}).waitFor(timeout);
    assert.equal(await badge.getAttribute('aria-pressed'),'true');
    await row.hover();
    const quickEdit=row.locator('.message-actions').getByRole('button',{name:'Edit message',exact:true});
    await quickEdit.press('Enter');
    await owner.locator('#composer-context').getByText('Editing message',{exact:true}).waitFor(timeout);
    await owner.locator('#composer-context').getByRole('button',{name:'Cancel',exact:true}).click();
    const incoming=await message(member,'Browser message');
    assert.equal(await incoming.locator('.message-actions').getByRole('button',{name:'Edit message',exact:true}).count(),0);
    const desktopActionsButton=row.getByRole('button',{name:'More message actions',exact:true});
    await desktopActionsButton.press('Enter');
    assert.equal(await row.locator('.message-menu > button').last().getAttribute('data-action'),'delete');
    await owner.keyboard.press('Escape');
    assert.equal(await desktopActionsButton.evaluate(el=>{
        const style=getComputedStyle(el);
        return document.activeElement===el && style.outlineStyle==='none' && style.backgroundImage.startsWith('linear-gradient');
    }),true);
    await desktopActionsButton.press('Enter');
    await row.getByRole('button',{name:'Add reaction',exact:true}).click();
    const reaction=owner.getByRole('dialog',{name:'Add reaction'});
    await reaction.getByRole('button',{name:'Recent',exact:true}).waitFor(timeout);
    let releasePicker;
    const pick=new Promise(resolve=>{ releasePicker=resolve; });
    await owner.route(mutationURL,async route=>{ await pick; await route.continue(); },{times:1});
    const pickerResponse=owner.waitForResponse(response=>response.url().endsWith('/messages/reaction'));
    await reaction.getByRole('button',{name:'thumbs up',exact:true}).click();
    await row.locator('.reactions').getByText('👍🏽').waitFor(timeout);
    releasePicker();
    await pickerResponse;
    await message(member,'Browser message');
    await json(owner,`/w/${ws}/account/status`,{status:'Reviewing drafts',emoji:'📚'});
    const statusBadge='.author-avatar .avatar-status-badge[title="Reviewing drafts"]';
    await member.locator('#timeline .message').filter({hasText:'Browser message'}).locator(statusBadge).waitFor(timeout);
    await owner.locator('#face-stack .avatar-status-badge[title="Reviewing drafts"]').waitFor(timeout);
    assert.equal(await row.locator('.message-byline').getByText('📚',{exact:true}).count(),0);
    await row.hover();
    await row.getByRole('button',{name:'Reply in thread',exact:true}).click();
    const thread=owner.locator('#thread-form');
    const replyField=thread.locator('.cm-content');
    const replyEditor=thread.locator('.cm-editor');
    await replyField.waitFor(timeout);
    const initialHeight=await replyEditor.evaluate(el=>el.offsetHeight);
    await writeEditor(replyField,'first\nsecond\nthird\nfourth\nfifth\nsixth');
    assert.ok(await replyEditor.evaluate(el=>el.offsetHeight)>initialHeight);
    assert.equal(await thread.locator('.composer-format button').count(),9);
    await thread.getByRole('button',{name:'Toggle formatting toolbar'}).click();
    await thread.locator('.composer-format').waitFor({state:'hidden'});
    await owner.locator('#composer .composer-format').waitFor({state:'hidden'});
    await thread.getByRole('button',{name:'Toggle formatting toolbar'}).click();
    await thread.locator('.composer-format').waitFor(timeout);
    for (const [setting,radius] of [['square',0],['small',7],['medium',12],['large',22],['full',26]]) {
        await owner.locator('html').evaluate((root,radius)=>root.dataset.radius=radius,setting);
        for (const form of [owner.locator('#composer'),thread]) {
            const corners=await form.evaluate(form=>[
                getComputedStyle(form).borderTopLeftRadius,
                getComputedStyle(form.querySelector('.composer-format')).borderTopLeftRadius,
            ]);
            assert.deepEqual(corners,[`${radius}px`,`${Math.max(0,radius-1)}px`]);
        }
    }
    await owner.locator('html').evaluate(root=>root.dataset.radius='medium');
    await writeEditor(replyField,'thread formatting');
    await replyField.press('ControlOrMeta+a');
    await replyField.press('Control+b');
    assert.equal(await replyField.locator('.markup-bold').textContent(),'thread formatting');
    await replyField.press('Enter');
    await owner.locator('#thread-timeline .message-body strong').getByText('thread formatting',{exact:true}).waitFor(timeout);
    const replyBadge=owner.locator('#thread-timeline .message').filter({hasText:'thread formatting'}).locator(statusBadge);
    await replyBadge.waitFor(timeout);
    await json(owner,`/w/${ws}/account/status`,{status:'',emoji:''});
    await owner.locator('#thread-timeline .message').filter({hasText:'thread formatting'}).locator('.avatar-status-badge')
        .waitFor({state:'hidden',...timeout});
    assert.equal(await replyEditor.evaluate(el=>el.offsetHeight),initialHeight);
    const previousThreadWidth=await panelWidth(drawer);
    await drawer.press('End');
    assert.equal(await panelWidth(drawer),Number(await drawer.getAttribute('aria-valuemax')));
    assert.ok(await panelWidth(drawer)>560);
    assert.ok((await owner.locator('.content').boundingBox()).width>=290);
    await openRole(owner,'Close thread').click();
    await openRole(owner,'Toggle channel details').click();
    const detailsWidth=await panelWidth(drawer);
    assert.equal(detailsWidth,560);
    const drawerHandle=await drawer.boundingBox();
    const drawerX=drawerHandle.x+drawerHandle.width/2, drawerY=drawerHandle.y+180;
    await owner.mouse.move(drawerX,drawerY);
    await owner.mouse.down();
    await owner.mouse.move(drawerX+detailsWidth-previousThreadWidth,drawerY);
    await owner.mouse.up();
    await row.hover();
    await row.getByRole('button',{name:'More message actions',exact:true}).click();
    await row.getByRole('button',{name:'Quote message',exact:true}).click();
    await owner.locator('#composer-context').getByText('Quoting Browser Owner').waitFor(timeout);
    await owner.locator('#composer-context').getByText('Browser message bold text',{exact:true}).waitFor(timeout);
    await post(owner,'Browser quote');
    const quoted=await message(owner,'Browser quote');
    assert.match(await quoted.locator('blockquote').textContent(),/Browser message/);
    await quoted.hover();
    await quoted.getByRole('button',{name:'More message actions',exact:true}).click();
    await quoted.getByRole('button',{name:'Save message',exact:true}).click();
    await writeEditor(editor(owner),'> Quoted context\n> Continued');
    await editor(owner).locator('.markup-quote').first().waitFor(timeout);
    assert.doesNotMatch(await editor(owner).textContent(),/>/);
    await owner.locator('#composer').getByRole('button',{name:'Send message',exact:true}).click();
    await owner.locator('#timeline blockquote.manual-quote').filter({hasText:/Quoted context.*Continued/s}).waitFor(timeout);
    await openRole(owner,'Saved').click();
    await owner.locator('#panel-page').getByText('Browser quote',{exact:true}).waitFor(timeout);
    await owner.reload();
    await owner.locator('#panel-page').getByText('Browser quote',{exact:true}).waitFor(timeout);
    await openRole(owner,'Home').click();

    let completeSearch;
    await owner.route(`**/w/${ws}/panels/search?*`,async route=>{
        await new Promise(resolve=>{ completeSearch=resolve; });
        await route.continue();
    },{times:1});
    await owner.locator('#top-search').click();
    await owner.locator('#page-progress').waitFor(timeout);
    assert.equal(await owner.locator('#shell').evaluate(el=>el.inert),true);
    while (!completeSearch) await new Promise(resolve=>setTimeout(resolve,10));
    completeSearch();
    await owner.getByRole('searchbox').waitFor(timeout);
    assert.equal(await owner.locator('#shell').evaluate(el=>el.inert),false);
    const searchBox=await owner.locator('.search-page-form input').boundingBox();
    const searchButton=await owner.locator('.search-page-form button').boundingBox();
    const searchIcon=await owner.locator('.search-page-form .icon').boundingBox();
    assert.equal(searchBox.y,searchButton.y);
    assert.equal(searchBox.height,searchButton.height);
    assert.ok(Math.abs(searchBox.y+searchBox.height/2-searchIcon.y-searchIcon.height/2)<1);
    await owner.getByRole('searchbox').fill('Browser quote');
    await owner.locator('#panel-page .directory-card [data-result] .directory-channel-icon').first().waitFor(timeout);
    await owner.keyboard.press('Escape');
    assert.equal(await owner.locator('#dialog').evaluate(dialog=>dialog.open),false);
    assert.equal(await owner.locator('[data-do=theme]').count(),0);
    await openRole(owner,'Profile menu').click();
    await openRole(owner,'Preferences').click();
    await owner.locator('[data-preference-tab=appearance]').click();
    await owner.getByLabel('Color scheme').selectOption('dark');
    await openRole(owner,'Save preferences').click();
    await owner.waitForFunction(()=>document.documentElement.dataset.theme==='dark',{},timeout);
    await owner.reload();
    await owner.getByLabel('Color scheme').waitFor(timeout);
    assert.equal(await owner.locator('html').getAttribute('data-theme'),'dark');
    await owner.getByLabel('Color scheme').selectOption('light');
    await openRole(owner,'Save preferences').click();
    await owner.waitForFunction(()=>document.documentElement.dataset.theme==='light',{},timeout);
    await owner.locator('.rail [data-do=chat]').click();

    await owner.locator('[data-do=new-channel]').first().click();
    await owner.locator('#channel-name-rules').getByText(/Start with a letter or number/).waitFor(timeout);
    await owner.mouse.click(10,10);
    await owner.locator('#dialog').waitFor({state:'hidden',...timeout});
    await owner.locator('[data-do=new-channel]').first().click();
    await owner.getByLabel('Channel name').fill('browser-lab');
    await owner.getByLabel('Description').fill('Created by the browser test');
    await owner.locator('#dialog').getByRole('button',{name:'Create channel'}).click();
    await owner.getByRole('heading',{name:'browser-lab',exact:true}).waitFor(timeout);
    await owner.locator('[data-do=new-section]').click();
    await owner.getByLabel('Section name').fill('Browser projects');
    await owner.locator('#dialog').getByRole('button',{name:'Create section'}).click();
    await owner.getByRole('button',{name:'Browser projects',exact:true}).waitFor(timeout);
    await owner.locator('[data-do=move-channel]').click();
    await owner.getByRole('combobox',{name:'Section',exact:true}).selectOption({label:'Browser projects'});
    await owner.locator('#dialog').getByRole('button',{name:'Move',exact:true}).click();
    const custom=owner.locator('.side-section').filter({hasText:'Browser projects'});
    await custom.locator('.side-row').getByText('browser-lab',{exact:true}).waitFor(timeout);
    await custom.getByRole('button',{name:'Toggle Browser projects'}).click();
    await custom.locator('.side-row').waitFor({state:'hidden'});
    await openRole(owner,'Browser projects').click();
    await owner.getByLabel('Sort conversations').selectOption('alphabetical');
    await owner.getByLabel('Keep unread conversations at the top').check();
    await openRole(owner,'Save section').click();
    await owner.getByRole('dialog',{name:'Edit section'}).waitFor({state:'hidden'});
    await custom.getByRole('button',{name:'Toggle Browser projects'}).click();
    await custom.locator('.side-row').waitFor(timeout);
    const savedSection=(await json(owner,`/w/${ws}/state`)).sections.find(section=>section.name==='Browser projects');
    assert.equal(savedSection.sort,'alphabetical');
    assert.equal(savedSection.unread_first,1);

    await openRole(owner,'Insights').click();
    await owner.getByRole('heading',{name:'Workspace insights'}).waitFor(timeout);
    await openRole(owner,'Organization').click();
    await owner.getByRole('heading',{name:'Organization insights'}).waitFor(timeout);
    await owner.getByLabel('Time range').selectOption('7');
    await owner.waitForURL(/analytics\/organization\?days=7/);
    await owner.reload();
    await owner.getByRole('heading',{name:'Organization insights'}).waitFor(timeout);
    assert.equal(await owner.getByLabel('Time range').inputValue(),'7');
    await openRole(owner,'Settings').click();
    const settingsPath=`/app/${root.workspaces[0].url_key}/settings`;
    await openRole(owner,'Members and roles').click();
    await owner.getByLabel('Role for Browser Member').waitFor(timeout);
    execFileSync('python3',['-c',`
import sqlite3, sys
with sqlite3.connect(sys.argv[1]) as db:
    for i in range(41):
        user = db.execute('INSERT INTO users(email,name,initials) VALUES(?,?,?)',
                          (f'settings-page-{i:02d}@example.test', f'Settings member {i:02d}', 'SM')).lastrowid
        db.execute("INSERT INTO members(workspace_id,user_id,role) VALUES(?,?,'member')", (int(sys.argv[2]),user))
`,env.BARE_DB,String(ws)]);
    await owner.goto(base+settingsPath+'/people');
    await owner.waitForURL('**/settings/members');
    const memberRows=owner.locator('.workspace-members li');
    await memberRows.first().waitFor(timeout);
    assert.equal(await memberRows.count(),40);
    assert.equal(await memberRows.first().evaluate(row=>getComputedStyle(row).borderBottomWidth),'1px');
    assert.equal(await memberRows.last().evaluate(row=>getComputedStyle(row).borderBottomWidth),'0px');
    await openRole(owner,'Next').click();
    await owner.waitForURL(/settings\/members\?after=\d+/);
    const lastMember=owner.getByLabel('Role for Settings member 40');
    await lastMember.waitFor(timeout);
    await owner.reload();
    await lastMember.waitFor(timeout);
    await owner.goBack();
    await owner.waitForURL('**/settings/members');
    await owner.getByLabel('Role for Browser Member').waitFor(timeout);
    await owner.getByRole('searchbox',{name:'Find a teammate'}).fill('settings-page-40@example.test');
    await lastMember.waitFor(timeout);
    assert.equal(await memberRows.count(),1);
    const narrow=await pageFor({width:375,height:760},true);
    await narrow.context().addCookies(await owner.context().cookies());
    await narrow.goto(base+settingsPath+'/members');
    await openRole(narrow,'Next').click();
    await narrow.getByLabel('Role for Settings member 40').waitFor(timeout);
    assert.equal(await narrow.locator('.workspace-members').evaluate(list=>list.scrollWidth<=list.clientWidth),true);
    await narrow.context().close();
    execFileSync('python3',['-c',`
import sqlite3, sys
with sqlite3.connect(sys.argv[1]) as db:
    db.execute('PRAGMA foreign_keys=ON')
    db.execute("DELETE FROM users WHERE email GLOB 'settings-page-*@example.test'")
`,env.BARE_DB]);

    await openRole(owner,'Invitations').click();
    await owner.getByRole('heading',{name:'Pending invitations'}).waitFor(timeout);
    await openRole(owner,'Signup links').click();
    await owner.getByText('New members need an invitation.',{exact:true}).waitFor(timeout);
    await openRole(owner,'Edit signup rules').click();
    await owner.getByLabel('Who can sign up').selectOption('public');
    await openRole(owner,'Save signup rules').click();
    await owner.getByRole('dialog',{name:'Signup rules'}).waitFor({state:'hidden'});
    await owner.context().grantPermissions(['clipboard-read','clipboard-write']);
    await openRole(owner,'Copy link for Default signup link').click();
    await owner.getByText('Signup link copied.',{exact:true}).waitFor(timeout);
    assert.match(await owner.evaluate(()=>navigator.clipboard.readText()),/\/login\?join=[a-f0-9]{32}$/);
    await openRole(owner,'Create link').click();
    const createLink=owner.getByRole('dialog',{name:'Create signup link'});
    await createLink.getByLabel('Link name').fill('Workshop');
    await openRole(createLink,'Create link').click();
    await openRole(owner,'Copy link for Workshop').waitFor(timeout);
    const workshop=owner.locator('.signup-links li').filter({hasText:'Workshop'});
    await workshop.locator('summary').click();
    await openRole(workshop,'Revoke link').click();
    await openRole(owner.getByRole('dialog'),'Revoke link').click();
    await workshop.getByText('Revoked',{exact:true}).waitFor(timeout);
    await workshop.locator('summary').click();
    await openRole(workshop,'Replace revoked link').click();
    await openRole(owner.getByRole('dialog'),'Replace link').click();
    await openRole(owner,'Copy link for Workshop').waitFor(timeout);
    await owner.reload();
    await openRole(owner,'Copy link for Workshop').waitFor(timeout);
    await openRole(owner,'Edit signup rules').click();
    await owner.getByLabel('Who can sign up').selectOption('invite');
    await openRole(owner,'Save signup rules').click();
    await workshop.getByText('Paused',{exact:true}).waitFor(timeout);
    await openRole(owner,'Audit log').click();
    await owner.locator('#audit-results table').waitFor(timeout);
    await owner.reload();
    await owner.locator('#audit-results table').waitFor(timeout);
    assert.equal(await owner.locator('#audit-results tbody tr:last-child td').first()
        .evaluate(cell=>getComputedStyle(cell).borderBottomWidth),'0px');
    await openRole(owner,'Integrations').click();
    const integrationActions=owner.locator('.box-actions');
    await integrationActions.getByRole('button',{name:'Manage bots'}).waitFor(timeout);
    assert.equal(await integrationActions.evaluate(el=>{
        const [a,b]=[...el.children].map(child=>child.getBoundingClientRect());
        return b.x-a.right===8 && a.y===b.y;
    }),true);
    await openRole(owner,'Manage bots').click();
    await owner.getByRole('heading',{name:'Workspace bots'}).waitFor(timeout);
    await owner.reload();
    await owner.getByRole('heading',{name:'Workspace bots'}).waitFor(timeout);
    await openRole(owner,'Create bot').click();
    await owner.getByLabel('Bot name').fill('Browser Bot');
    await owner.getByRole('dialog',{name:'Create bot'}).getByRole('button',{name:'Create bot'}).click();
    const tokenDialog=owner.getByRole('dialog',{name:'Bot token'});
    await tokenDialog.getByRole('button',{name:'Copy',exact:true}).click();
    await tokenDialog.getByRole('button',{name:'Copied!',exact:true}).waitFor(timeout);
    assert.equal(await owner.evaluate(()=>navigator.clipboard.readText()),await tokenDialog.getByRole('textbox').inputValue());
    await tokenDialog.getByRole('button',{name:'Close'}).click();
    await owner.getByRole('heading',{name:'Browser Bot',level:1}).waitFor(timeout);
    await owner.getByLabel('Channel',{exact:true}).selectOption(String(channel));
    await openRole(owner,'Grant access').click();
    await openRole(owner,'Revoke').waitFor(timeout);
    await owner.reload();
    await openRole(owner,'Revoke').waitFor(timeout);
    await owner.getByRole('link',{name:'Workspace bots'}).click();
    await owner.getByRole('link',{name:'Manage',exact:true}).click();
    await openRole(owner,'Revoke').click();
    await owner.getByText('No channels granted.',{exact:true}).waitFor(timeout);
    await openRole(owner,'Disable token').click();
    await owner.getByRole('dialog').getByRole('button',{name:'Disable token',exact:true}).click();
    await openRole(owner,'Create new token').waitFor(timeout);
    await owner.getByRole('link',{name:'Workspace bots'}).click();
    await owner.getByRole('link',{name:'Integrations',exact:true}).click();
    if (process.env.CHAT_SCREENSHOTS) await owner.screenshot({path:'build/chat-integrations.png'});
    await owner.getByRole('link',{name:'general',exact:true}).click();
    await owner.getByRole('heading',{name:'general',exact:true}).waitFor(timeout);

    await openRole(owner,'Record voice message').click();
    await owner.locator('#dialog').getByLabel('Microphone',{exact:true}).waitFor(timeout);
    await owner.locator('#dialog').getByRole('button',{name:'Start recording',exact:true}).click();
    await owner.locator('#dialog').getByText('Recording…',{exact:true}).waitFor(timeout);
    await owner.waitForTimeout(1000);
    await owner.locator('#dialog').getByRole('button',{name:'Stop',exact:true}).click();
    await owner.locator('#dialog').getByRole('button',{name:'Send recording',exact:true}).click();
    await owner.locator('#timeline audio').waitFor(timeout);

    await openRole(owner,'Record video message').click();
    await owner.locator('#dialog').getByLabel('Camera',{exact:true}).waitFor(timeout);
    await owner.locator('#dialog').getByRole('button',{name:'Start recording',exact:true}).click();
    await owner.locator('#dialog').getByText('Recording…',{exact:true}).waitFor(timeout);
    await owner.waitForTimeout(1000);
    await owner.locator('#dialog').getByRole('button',{name:'Stop',exact:true}).click();
    await owner.locator('#dialog').getByRole('button',{name:'Send recording',exact:true}).click();
    await owner.locator('#timeline video').waitFor(timeout);
    await owner.locator('#dialog').waitFor({state:'hidden'});

    await owner.evaluate(()=>navigator.serviceWorker.ready);
    await owner.context().setOffline(true);
    await editor(owner).fill('Queued while offline');
    assert.match(await editor(owner).textContent(),/Queued while offline/);
    await openRole(owner,'Send message').click();
    await owner.locator('#timeline').getByText('Waiting for connection').waitFor(timeout);
    await owner.context().setOffline(false);
    await message(member,'Queued while offline');
    assert.equal(await member.locator('#timeline .message-body').getByText('Queued while offline',{exact:true}).count(),1);

    const memberId=(await json(member,'/state')).me.id;
    const dm=(await json(owner,endpoint+'/dm',{user:memberId})).id;
    await owner.goto(base+`/?w=${ws}&c=${dm}`);
    await member.goto(base+`/?w=${ws}&c=${dm}`);
    await owner.getByRole('heading',{name:'Browser Member',level:1,exact:true}).waitFor(timeout);
    await post(owner,'One-to-one history survives closing');
    await message(owner,'One-to-one history survives closing');
    await member.getByRole('heading',{name:'Browser Owner',level:1,exact:true}).waitFor(timeout);
    await member.goto(base+'/?w='+ws+'&c='+channel);
    await (await message(member,'Queued while offline')).getByRole('button',{name:'Browser Owner',exact:true}).click();
    const authorProfile=member.getByRole('dialog',{name:'Browser Owner'});
    await authorProfile.getByRole('heading',{name:'Browser Owner',exact:true}).waitFor(timeout);
    await authorProfile.getByRole('button',{name:'Message',exact:true}).click();
    await member.getByRole('heading',{name:'Browser Owner',level:1,exact:true}).waitFor(timeout);
    const third=await pageFor();
    const thirdInvite=await json(owner,endpoint+'/invite',{email:'third@example.test',role:'member'});
    await register(third,'Browser Third','third@example.test',thirdInvite.url);
    const conversation=owner.locator('#conversation');
    const recipient=owner.getByRole('combobox',{name:/Find a teammate/});
    const suggestions=conversation.getByRole('listbox',{name:'Teammates'});
    const chooseRecipient=async name=>{
        await recipient.fill(name);
        await suggestions.getByRole('option',{name:new RegExp(name)}).click();
    };
    await openRole(owner,'DMs').click();
    await conversation.getByRole('heading',{name:'New direct message'}).waitFor(timeout);
    assert.equal(await owner.locator('#dialog').evaluate(dialog=>dialog.open),false);
    assert.equal(await owner.locator('#panel-page').isVisible(),false);
    assert.equal(new URL(owner.url()).pathname.split('/').at(-1),'dm');
    await suggestions.getByRole('option',{name:/Browser Member/}).waitFor(timeout);
    assert.ok(await conversation.locator('.recipient-results').evaluate(el=>parseFloat(getComputedStyle(el).borderTopLeftRadius)>0));
    await recipient.press('Escape');
    assert.equal(await recipient.getAttribute('aria-expanded'),'false');
    assert.equal(await recipient.evaluate(el=>{
        const style=getComputedStyle(el);
        return document.activeElement===el && style.outlineStyle==='none' && style.backgroundImage==='none';
    }),true);
    await recipient.fill('Browser Member');
    const memberOption=suggestions.getByRole('option',{name:/Browser Member/});
    await memberOption.waitFor(timeout);
    await recipient.press('ArrowDown');
    assert.equal(await memberOption.getAttribute('aria-selected'),'true');
    assert.equal(await recipient.getAttribute('aria-activedescendant'),await memberOption.getAttribute('id'));
    await recipient.press('Enter');
    await openRole(owner,'Remove Browser Member').waitFor(timeout);
    await recipient.click();
    await suggestions.getByRole('option',{name:/Browser Third/}).waitFor(timeout);
    assert.equal(await memberOption.count(),0);
    await recipient.press('Escape');
    await message(owner,'One-to-one history survives closing');
    await writeEditor(editor(owner),'Draft for one recipient');
    const existingCount=(await json(owner,`/w/${ws}/state`)).channels.length;
    await chooseRecipient('Browser Third');
    await conversation.getByText('This will start a new conversation.',{exact:true}).waitFor(timeout);
    assert.equal(await conversation.getByText('One-to-one history survives closing',{exact:true}).count(),0);
    assert.equal(await owner.locator('#message-body').inputValue(),'');
    assert.equal((await json(owner,`/w/${ws}/state`)).channels.length,existingCount);
    await openRole(owner,'Remove Browser Third').click();
    await message(owner,'One-to-one history survives closing');
    assert.equal(await owner.locator('#message-body').inputValue(),'Draft for one recipient');
    await writeEditor(editor(owner),'');
    await chooseRecipient('Browser Third');
    await conversation.getByText('This will start a new conversation.',{exact:true}).waitFor(timeout);
    await openRole(owner,'Attach a file').waitFor(timeout);
    await openRole(owner,'Add emoji').waitFor(timeout);
    await openRole(owner,'Record voice message').waitFor(timeout);
    await openRole(owner,'Record video message').waitFor(timeout);
    await openRole(owner,'Schedule send options').waitFor(timeout);
    await post(owner,'**Group history follows this conversation.**');
    await owner.getByRole('heading',{name:'Browser Member, Browser Third',level:1,exact:true}).waitFor(timeout);
    await (await message(owner,'Group history follows this conversation.')).locator('.message-body strong').waitFor(timeout);
    const groupNotice=owner.locator('#timeline .system-message');
    await groupNotice.getByText('Added Browser Member and Browser Third to the conversation.',{exact:true}).waitFor(timeout);
    assert.equal(await groupNotice.count(),1);
    const groupId=new URL(owner.url()).pathname.split('/').at(-1);
    await openRole(owner,'DMs').click();
    await chooseRecipient('Browser Third');
    await conversation.getByText('This will start a new conversation.',{exact:true}).waitFor(timeout);
    await chooseRecipient('Browser Member');
    await message(owner,'Group history follows this conversation.');
    await conversation.getByRole('button',{name:'Open conversation',exact:true}).click();
    await owner.waitForURL(url=>url.pathname.endsWith('/'+groupId),timeout);
    await message(owner,'Group history follows this conversation.');
    const closeDm=async()=>{
        const close=owner.locator('.drawer [data-do=hide-chat]');
        if(!await close.isVisible()) await owner.locator('#channel-title').click();
        await close.click();
        await owner.locator('#dialog').getByRole('button',{name:'Close direct message',exact:true}).click();
    };
    await closeDm();
    await owner.locator(`#sidebar-groups [data-channel="${groupId}"]`).waitFor({state:'detached',...timeout});
    await openRole(owner,'Profile menu').click();
    await openRole(owner,'Archived conversations').click();
    await owner.locator('#panel-page .feature-row').filter({hasText:'Browser Member, Browser Third'})
        .getByRole('button',{name:'Reopen',exact:true}).click();
    await message(owner,'Group history follows this conversation.');
    const composedGroupUrl=owner.url();
    await openRole(owner,'DMs').click();
    await chooseRecipient('Browser Third');
    await conversation.getByText('This will start a new conversation.',{exact:true}).waitFor(timeout);
    await writeEditor(editor(owner),'An attachment can start a direct message.');
    await owner.locator('#composer input[name=attachment]').setInputFiles({name:'direct-upload.txt',mimeType:'text/plain',buffer:Buffer.from('Direct upload')});
    await owner.getByRole('heading',{name:'Browser Third',level:1,exact:true}).waitFor(timeout);
    await (await message(owner,'An attachment can start a direct message.')).getByText('direct-upload.txt',{exact:true}).waitFor(timeout);
    await owner.goto(composedGroupUrl);
    const mobile=await pageFor({width:320,height:780},true);
    const session=await owner.context().storageState();
    await mobile.context().addCookies(session.cookies);
    await mobile.goto(owner.url());
    await mobile.getByRole('heading',{name:'Browser Member, Browser Third',level:1,exact:true}).waitFor(timeout);
    const sidebarFixture=await owner.context().newPage();
    await sidebarFixture.route(`**/w/${ws}/state`,async route=>{
        const response=await route.fetch();
        const state=await response.json();
        state.channels.push(...Array.from({length:10},(_,index)=>({id:10000+index,kind:'dm',joined:1,
            name:`Sidebar fixture ${index}`,activity_at:3000000000+index})));
        await route.fulfill({response,json:state});
    });
    await sidebarFixture.goto(composedGroupUrl);
    const directRows=sidebarFixture.locator('#list-direct a');
    await directRows.first().waitFor(timeout);
    assert.equal(await directRows.count(),8);
    assert.deepEqual(await directRows.locator('.side-label').allTextContents(),Array.from({length:8},(_,index)=>`Sidebar fixture ${9-index}`));
    await openRole(sidebarFixture,'Show more').click();
    assert.ok(await directRows.count()>10);
    await openRole(sidebarFixture,'Show less').click();
    assert.equal(await directRows.count(),8);
    await sidebarFixture.close();
    await mobile.locator('#channel-badge .i-users').waitFor(timeout);
    assert.equal(await mobile.evaluate(()=>{
        const badge=document.querySelector('#channel-badge').getBoundingClientRect();
        const title=document.querySelector('#channel-title').getBoundingClientRect();
        const call=document.querySelector('.channel-header .call-tools').getBoundingClientRect();
        return title.left>badge.right && title.right<call.left && Math.abs((badge.top+badge.bottom)-(title.top+title.bottom))<2;
    }),true);
    assert.equal(await mobile.locator('#channel-name').evaluate(el=>el.scrollWidth>el.clientWidth),true);
    const dmLink=owner.locator('#sidebar-groups').getByRole('link',{name:/Browser Member$/});
    await mobile.goto(new URL(await dmLink.getAttribute('href'),base).href);
    await mobile.locator('#channel-badge .avatar').waitFor(timeout);
    assert.equal(await mobile.evaluate(()=>{
        const badge=document.querySelector('#channel-badge').getBoundingClientRect();
        const avatar=document.querySelector('#channel-badge .avatar').getBoundingClientRect();
        return badge.x===avatar.x && badge.y===avatar.y && badge.width===avatar.width && badge.height===avatar.height;
    }),true);
    for (const name of ['Start video call','Call options']) {
        const {width,height}=await headerCall(mobile,name).boundingBox();
        assert.ok(width>=44 && height>=44);
    }
    const callOptions=headerCall(mobile,'Call options');
    await callOptions.press('Enter');
    await headerCall(mobile,'Start audio call').waitFor(timeout);
    await headerCall(mobile,'Start audio call').press('Escape');
    assert.equal(await callOptions.getAttribute('aria-expanded'),'false');
    assert.equal(await callOptions.evaluate(el=>el===document.activeElement),true);
    await callOptions.click();
    await mobile.context().setOffline(true);
    await mobile.waitForFunction(()=>document.querySelector('.call-options-trigger').disabled);
    assert.equal(await headerCall(mobile,'Start video call').isDisabled(),true);
    assert.equal(await callOptions.getAttribute('aria-expanded'),'false');
    await mobile.context().setOffline(false);
    await mobile.waitForFunction(()=>!document.querySelector('.call-options-trigger').disabled);
    const expires=Math.floor(Date.now()/1000)+5;
    await json(member,`/w/${ws}/account/status`,{status:'Reading on mobile',emoji:'📖',until:expires});
    const dmStatus=mobile.locator('#channel-badge .avatar-status-badge[title="Reading on mobile"]');
    await dmStatus.waitFor(timeout);
    assert.equal(await dmStatus.textContent(),'📖');
    await dmStatus.waitFor({state:'hidden',...timeout});
    await json(member,`/w/${ws}/account/status`,{status:'',emoji:''});
    const mobileWorkspace=await json(owner,endpoint+'/workspace',{name:'Mobile preview'});
    await mobile.reload();
    await mobile.locator('#mobile-sidebar').click();
    await mobile.locator('#workspace-toggle').click();
    await mobile.locator('#workspace-menu').getByRole('button',{name:/Mobile preview/}).click();
    await mobile.getByRole('heading',{name:'general',level:1}).waitFor(timeout);
    assert.equal((await json(mobile,`/w/${mobileWorkspace.id}/state`)).workspaces.find(row=>row.id===mobileWorkspace.id).name,'Mobile preview');
    await mobile.locator('#mobile-sidebar').click();
    await mobile.locator('#workspace-toggle').click();
    await mobile.locator(`#workspace-menu [data-switch="${ws}"]`).click();
    await mobile.locator(`#workspace-menu [data-switch="${ws}"][aria-current=true]`).waitFor({state:'attached',...timeout});
    await mobile.locator('#mobile-sidebar').click();
    await mobile.locator('#workspace-sidebar').waitFor(timeout);
    await mobile.locator('#mobile-sidebar').tap();
    await mobile.locator('#workspace-sidebar').waitFor({state:'hidden',...timeout});
    if (process.env.CHAT_SCREENSHOTS) await mobile.screenshot({path:'build/chat-mobile-dm.png'});
    await mobile.locator('#mobile-sidebar').tap();
    await openRole(mobile,'New message').tap();
    const mobileRecipient=mobile.getByRole('combobox',{name:/Find a teammate/});
    const mobileOption=mobile.getByRole('option',{name:/Browser Third/});
    await mobileOption.waitFor(timeout);
    assert.ok(await mobileOption.evaluate(el=>el.getBoundingClientRect().height>=44));
    await mobileOption.tap();
    await openRole(mobile,'Remove Browser Third').waitFor(timeout);
    assert.equal(await mobileRecipient.getAttribute('aria-expanded'),'false');
    await openRole(mobile,'Cancel').tap();
    const convert=owner.getByRole('button',{name:'Convert to private channel',exact:true});
    if (!await convert.isVisible()) await openRole(owner,'Browser Member, Browser Third').click();
    await convert.click();
    await owner.getByLabel('Channel name').fill('group-browser');
    await owner.locator('#dialog').getByRole('button',{name:'Convert to private channel',exact:true}).click();
    await owner.getByRole('heading',{name:'group-browser',exact:true}).waitFor(timeout);
    await message(owner,'Group history follows this conversation.');
    const conversion=owner.locator('.system-message').filter({hasText:'Converted to a private channel'});
    await conversion.hover();
    await conversion.getByRole('button',{name:'More message actions'}).click();
    await conversion.getByRole('button',{name:'Save message'}).waitFor(timeout);
    await owner.keyboard.press('Escape');
    await openRole(owner,'People').click();
    await openRole(owner,'User groups').click();
    await openRole(owner,'New group').click();
    await owner.getByLabel('Group handle').fill('browser-design');
    await openRole(owner,'Create group').click();
    await owner.getByText('@browser-design',{exact:true}).waitFor(timeout);
    const groupRow=owner.locator('.group-directory .feature-row').filter({hasText:'@browser-design'});
    await groupRow.getByRole('button',{name:'Auto-join channels'}).click();
    const autoJoin=owner.getByRole('dialog',{name:'Auto-join channels'});
    await autoJoin.getByText('No auto-join channels yet.',{exact:false}).waitFor(timeout);
    await openRole(autoJoin,'Add channels').click();
    await autoJoin.getByRole('searchbox',{name:'Find a channel'}).fill('group-browser');
    const addChannel=autoJoin.getByRole('button',{name:'Add group-browser'});
    await addChannel.click();
    await autoJoin.getByRole('status').getByText('Added group-browser.').waitFor(timeout);
    await openRole(autoJoin,'Auto-join list').click();
    await autoJoin.getByText('Private channel',{exact:true}).waitFor(timeout);
    await openRole(autoJoin,'Close').click();
    await groupRow.getByRole('button',{name:'Manage members'}).click();
    const groupMembers=owner.getByRole('dialog',{name:'Group members'});
    await groupMembers.getByText('No one has joined this group yet.').waitFor(timeout);
    await openRole(groupMembers,'Add people').click();
    await groupMembers.getByRole('searchbox',{name:'Find someone to add'}).fill('Browser Member');
    await openRole(groupMembers,'Add Browser Member').click();
    await groupMembers.getByRole('status').getByText('Added Browser Member.').waitFor(timeout);
    await openRole(groupMembers,'Current members').click();
    await openRole(groupMembers,'Remove Browser Member').click();
    await groupMembers.getByText('No one has joined this group yet.').waitFor(timeout);
    await openRole(groupMembers,'Close').click();
    await groupRow.getByRole('button',{name:'Auto-join channels'}).click();
    await openRole(autoJoin,'Remove group-browser').click();
    await autoJoin.getByText('No auto-join channels yet.',{exact:false}).waitFor(timeout);
    await openRole(autoJoin,'Close').click();
    await member.goto(owner.url());
    await member.getByText('@browser-design',{exact:true}).waitFor(timeout);
    assert.equal(await openRole(member,'New group').count(),0);
    const groupUrl=new URL(owner.url());
    const workspaceHome=groupUrl.pathname.replace(/\/groups$/,'');
    for (const [target,status,title] of [
        ['/missing-page',404,'Page not found'],
        [workspaceHome+'/missing-page',404,'Page not found'],
        [workspaceHome+'/channel/99999-missing',404,'Page not found'],
        [workspaceHome+'/profile/missing',404,'Page not found'],
        [workspaceHome+'/settings/general',403,'Access denied'],
    ]) {
        assert.equal((await member.goto(base+target)).status(),status);
        await member.getByRole('heading',{name:title}).waitFor(timeout);
    }
    await member.goto(groupUrl.href);
    await member.getByText('@browser-design',{exact:true}).waitFor(timeout);
    const viewport=owner.viewportSize();
    await owner.setViewportSize({width:1680,height:900});
    await owner.locator('#activity-button').click();
    const activityBounds=await owner.locator('.activity-page').boundingBox();
    assert.equal(activityBounds.width,1050);
    for (const [label,selector] of [['Threads','.threads-page'],['Files','.files-page'],['Channels','.channels-directory'],['People','.people-directory']]) {
        await owner.locator('.side-primary').getByRole('button',{name:label,exact:true}).click();
        const bounds=await owner.locator(selector).boundingBox();
        assert.deepEqual([bounds.x,bounds.width],[activityBounds.x,activityBounds.width]);
        assert.ok(await owner.locator(`${selector} .directory-card`).isVisible());
        if (label==='Threads') {
            const last=owner.locator('#result-feed .thread-row').last();
            assert.equal(await last.evaluate(row=>getComputedStyle(row).borderBottomWidth),'0px');
        }
    }
    await owner.setViewportSize(viewport);
    const threadDirectory=(await json(owner,endpoint+'/channel',{name:'browser-threads'})).id;
    const threadSend=`/w/${ws}/c/${threadDirectory}/messages/send`;
    const threadRoot=(await json(owner,threadSend,{body:'Workspace thread to read'})).id;
    await json(owner,threadSend,{body:'Opening the latest reply',thread:threadRoot});
    const manualRoot=(await json(owner,threadSend,{body:'Workspace thread to mark manually'})).id;
    await json(owner,threadSend,{body:'Separate unread reply',thread:manualRoot});
    await member.locator('.side-primary').getByRole('button',{name:'Threads',exact:true}).click();
    const threads=member.locator('.threads-page');
    await threads.getByRole('button',{name:'Unread',exact:true}).click();
    await member.waitForURL(url=>url.searchParams.get('filter')==='unread');
    const linked=threads.locator(`[data-thread="${threadRoot}"]`);
    const manual=threads.locator('.thread-row').filter({hasText:'Workspace thread to mark manually'});
    await manual.getByRole('button',{name:'Mark thread as read'}).click();
    await manual.waitFor({state:'detached',...timeout});
    await linked.locator('.thread-unread-label').waitFor(timeout);
    await linked.click();
    await member.locator('#thread-timeline').getByText('Opening the latest reply').waitFor(timeout);
    await member.goBack();
    await threads.getByRole('button',{name:'Read',exact:true}).click();
    await member.waitForURL(url=>url.searchParams.get('filter')==='read');
    await linked.waitFor(timeout);
    await manual.waitFor(timeout);
    assert.equal(await linked.locator('.thread-unread-label').count(),0);
    execFileSync('python3',['-c',`
import sqlite3, sys
with sqlite3.connect(sys.argv[1]) as db:
    channel, author = map(int, sys.argv[2:])
    for i in range(81):
        root = db.execute('INSERT INTO messages(channel_id,user_id,body) VALUES(?,?,?)',
                          (channel, author, f'Browser thread page {i}')).lastrowid
        db.execute('INSERT INTO messages(channel_id,user_id,body,thread_id) VALUES(?,?,?,?)',
                   (channel, author, 'Reply for pagination', root))
`,env.BARE_DB,String(threadDirectory),String(root.me.id)]);
    await threads.getByRole('button',{name:'Unread',exact:true}).click();
    await threads.getByText('Browser thread page 80',{exact:true}).waitFor(timeout);
    await threads.getByRole('button',{name:'Next page'}).click();
    await threads.getByText('Browser thread page 40',{exact:true}).waitFor(timeout);
    await threads.getByRole('button',{name:'Next page'}).click();
    await threads.getByText('Browser thread page 0',{exact:true}).waitFor(timeout);
    await threads.getByRole('button',{name:'Previous page'}).click();
    await threads.getByText('Browser thread page 40',{exact:true}).waitFor(timeout);
    assert.equal(new URL(member.url()).searchParams.get('filter'),'unread');
    assert.equal(await third.evaluate(async workspace=>{
        const canvas=document.createElement('canvas');
        canvas.width=60;
        canvas.height=180;
        const ctx=canvas.getContext('2d');
        ctx.fillStyle='#246065';
        ctx.fillRect(0,0,60,180);
        const body=await new Promise(resolve=>canvas.toBlob(resolve));
        const token=document.querySelector('meta[name=csrf-token]').content;
        return (await fetch(`/w/${workspace}/profile/avatar`,{method:'POST',headers:{'X-CSRF-Token':token},body})).status;
    },ws),200);
    const peopleSearch=owner.getByRole('searchbox',{name:'Search by name or display name'});
    await peopleSearch.fill('no such teammate in the fixture');
    const emptyPeople=owner.locator('.people-directory .empty-state');
    await emptyPeople.getByText('No teammates found.',{exact:true}).waitFor(timeout);
    assert.equal(await emptyPeople.locator('svg').isVisible(),true);
    await peopleSearch.fill('Browser Third');
    await owner.locator('[data-person]').getByText('Browser Third').waitFor(timeout);
    await owner.reload();
    const thirdRow=owner.locator('[data-person]').filter({hasText:'Browser Third'});
    const croppedPortrait=async image=>{
        await image.evaluate(el=>el.decode());
        const [naturalWidth,naturalHeight,renderedWidth,renderedHeight,fit]=await image.evaluate(el=>[
            el.naturalWidth,el.naturalHeight,el.offsetWidth,el.offsetHeight,getComputedStyle(el).objectFit,
        ]);
        assert.deepEqual([naturalWidth,naturalHeight,fit],[60,180,'cover']);
        assert.equal(renderedWidth,renderedHeight);
    };
    await croppedPortrait(thirdRow.locator('.avatar img'));
    await thirdRow.click();
    await owner.getByRole('heading',{name:'Browser Third',exact:true,level:1}).waitFor(timeout);
    await croppedPortrait(owner.locator('.profile-hero .avatar img'));
    if (process.env.CHAT_SCREENSHOTS) await owner.screenshot({path:'build/chat-profile.png'});
    const profileUrl=owner.url();
    const workspaceKey=new URL(profileUrl).pathname.split('/')[2];
    assert.match(profileUrl,/\/app\/[a-f0-9]{10}\/profile\/browser-third$/);
    await owner.reload();
    await owner.getByRole('heading',{name:'Browser Third',exact:true,level:1}).waitFor(timeout);
    await owner.goBack();
    assert.equal(await owner.getByRole('searchbox',{name:'Search by name or display name'}).inputValue(),'Browser Third');
    await owner.goForward();
    await owner.waitForURL(profileUrl);
    const signedOut=await pageFor();
    await signedOut.goto(profileUrl);
    await signedOut.getByLabel('Email address').fill('owner@example.test');
    await signedOut.getByLabel('Password').fill('chat-browser-password');
    await openRole(signedOut,'Sign in').click();
    await signedOut.getByRole('heading',{name:'Browser Third',exact:true,level:1}).waitFor(timeout);
    await openRole(owner,'Channels').click();
    await owner.getByLabel('Filter channels').selectOption('private');
    await owner.getByRole('searchbox',{name:'Search by channel name or topic'}).fill('group-browser');
    await owner.locator('#panel-page .channel-directory-row').getByText('group-browser').waitFor(timeout);
    await owner.reload();
    await owner.locator('#panel-page .channel-directory-row').getByText('group-browser').waitFor(timeout);
    assert.equal(await owner.getByLabel('Filter channels').inputValue(),'private');
    await owner.locator('#panel-page .channel-directory-row').getByText('group-browser').click();
    await owner.getByRole('heading',{name:'group-browser',exact:true,level:1}).waitFor(timeout);

    const second=(await json(owner,endpoint+'/workspace',{name:'Browser Second Workspace'})).id;
    const secondKey=(await json(owner,'/state')).workspaces.find(workspace=>workspace.id===second).url_key;
    await owner.goto(base+'/?w='+second);
    await owner.getByRole('heading',{name:'general',level:1}).waitFor(timeout);
    await owner.waitForURL(new RegExp(`/app/${secondKey}/channel/\\d+-general$`));
    const recent=owner.getByRole('dialog',{name:'Recent chats'});
    let completeRecent;
    const pendingRecent=new Promise(resolve=>completeRecent=resolve);
    await owner.route(url=>url.pathname==='/recent-chats',async route=>{
        await pendingRecent;
        await route.continue();
    },{times:1});
    await openRole(owner,'Recent chats').click();
    await recent.getByRole('status').getByText('Loading recent chats…',{exact:true}).waitFor(timeout);
    await recent.evaluate(el=>Promise.all(el.getAnimations().map(animation=>animation.finished)));
    const recentLoading=await recent.boundingBox();
    completeRecent();
    await recent.getByRole('link',{name:/group-browser/}).waitFor(timeout);
    assert.match(await recent.getByRole('link').first().textContent(),/group-browser/);
    assert.equal(await recent.getByText('Browser Second Workspace',{exact:true}).count(),0);
    const recentTrigger=await openRole(owner,'Recent chats').boundingBox();
    const recentBounds=await recent.boundingBox();
    assert.deepEqual(recentBounds,recentLoading);
    assert.ok(Math.abs(recentTrigger.x-recentBounds.x)<2);
    assert.ok(recentBounds.y>=recentTrigger.y+recentTrigger.height && recentBounds.y<recentTrigger.y+recentTrigger.height+12);
    if (process.env.CHAT_SCREENSHOTS) await owner.screenshot({path:'build/chat-recent-desktop.png'});
    await owner.keyboard.press('Escape');
    await recent.waitFor({state:'hidden'});
    assert.equal(await openRole(owner,'Recent chats').evaluate(el=>document.activeElement===el),true);
    await owner.keyboard.press('Tab');
    await owner.keyboard.press('Shift+Tab');
    assert.equal(await openRole(owner,'Recent chats').evaluate(el=>{
        const style=getComputedStyle(el);
        return document.activeElement===el && style.outlineStyle==='none' && style.backgroundImage.startsWith('linear-gradient');
    }),true);
    await owner.keyboard.press('Enter');
    await recent.waitFor(timeout);
    await owner.mouse.click(16,100);
    await recent.waitFor({state:'hidden'});
    await owner.keyboard.press('Enter');
    await recent.getByRole('link',{name:/group-browser/}).click();
    await owner.getByRole('heading',{name:'group-browser',level:1}).waitFor(timeout);
    await recent.waitFor({state:'hidden'});
    assert.equal(new URL(owner.url()).pathname.split('/')[2],workspaceKey);
    await openRole(owner,'Go back').click();
    await owner.getByRole('heading',{name:'general',level:1}).waitFor(timeout);
    assert.equal(new URL(owner.url()).pathname.split('/')[2],secondKey);
    await openRole(owner,'Go forward').click();
    await owner.getByRole('heading',{name:'group-browser',level:1}).waitFor(timeout);

    await mobile.setViewportSize({width:390,height:844});
    await mobile.goto(base+'/?w='+ws+'&c='+channel);
    await mobile.getByRole('heading',{name:'general',exact:true}).waitFor(timeout);
    assert.equal(await mobile.locator('#top-search').isVisible(),false);
    assert.equal(await mobile.locator('.top .brand').isVisible(),false);
    assert.ok(await editor(mobile).evaluate(el=>parseFloat(getComputedStyle(el).fontSize))>=16);
    assert.equal(await editor(mobile).getAttribute('autocorrect'),'on');
    assert.equal(await editor(mobile).getAttribute('enterkeyhint'),'enter');
    assert.equal(await mobile.getByRole('button',{name:'Send messages with Enter'}).count(),0);
    await openRole(mobile,'Send message').waitFor(timeout);
    assert.ok(await mobile.locator('#composer').evaluate(el=>innerHeight-el.getBoundingClientRect().bottom>=12));
    await writeEditor(editor(mobile),'First line');
    await editor(mobile).press('Enter');
    await mobile.keyboard.insertText('Second line');
    assert.equal(await mobile.locator('#message-body').inputValue(),'First line\nSecond line');
    await mobile.evaluate(()=>{
        const viewport=window.visualViewport;
        Object.defineProperty(viewport,'height',{value:500,configurable:true});
        viewport.dispatchEvent(new Event('resize'));
    });
    await mobile.waitForFunction(()=>document.documentElement.hasAttribute('data-chat-keyboard'),null,timeout);
    assert.ok((await mobile.locator('#composer').boundingBox()).y+(await mobile.locator('#composer').boundingBox()).height<=500);
    await mobile.evaluate(()=>{
        delete window.visualViewport.height;
        window.visualViewport.dispatchEvent(new Event('resize'));
    });
    await mobile.waitForFunction(()=>!document.documentElement.hasAttribute('data-chat-keyboard'),null,timeout);
    await writeEditor(editor(mobile),'');
    assert.ok((await openRole(mobile,'Record voice message').boundingBox()).height>=44);
    assert.equal(await mobile.locator('#mobile-workspace-name').textContent(),root.workspaces[0].name);
    assert.equal(await mobile.locator('#channel-topic').isVisible(),false);
    assert.deepEqual(await mobile.locator('#composer .composer-format button').evaluateAll(buttons=>
        [...new Set(buttons.map(button=>button.getBoundingClientRect().top))].length),1);
    const mobileEdit=mobile.locator('#timeline .message-actions').getByRole('button',{name:'Edit message',exact:true}).last();
    await mobileEdit.tap();
    await mobile.locator('#composer-context').getByText('Editing message',{exact:true}).waitFor(timeout);
    await mobile.locator('#composer-context').getByRole('button',{name:'Cancel',exact:true}).tap();
    const mobileRow=mobile.locator('#timeline .message:not(.system-message)').last();
    assert.equal(await mobileRow.locator('.message-body').evaluate(el=>getComputedStyle(el).fontSize),'14.5px');
    const mobileMore=mobileRow.getByRole('button',{name:'More message actions',exact:true});
    const mobileMenu=mobileRow.locator('.message-menu');
    await mobileMore.click();
    assert.equal(await mobileMenu.getByRole('button',{name:'Reply in thread',exact:true}).count(),1);
    assert.equal(await mobileMenu.locator('.quick-reactions button').count(),3);
    assert.equal(await mobileMenu.locator(':scope > button').last().getAttribute('data-action'),'delete');
    await mobileMore.click();
    await mobileMenu.waitFor({state:'hidden',...timeout});
    await mobileMore.click();
    assert.equal(await mobileMenu.getByRole('button',{name:'Reply in thread',exact:true}).count(),1);
    await mobileMenu.getByRole('button',{name:'Reply in thread',exact:true}).click();
    await mobile.waitForURL(/\?t=\d+$/);
    const backThread=mobile.getByRole('button',{name:'Back to conversation',exact:true});
    await backThread.waitFor(timeout);
    assert.equal(await mobile.locator('#drawer').evaluate(el=>el.offsetWidth),390);
    assert.equal(await mobile.locator('#content').evaluate(el=>el.inert),true);
    assert.equal(await mobile.locator('#thread-form .cm-content').getAttribute('aria-label'),'Reply in #general');
    assert.ok(await mobile.locator('#thread-form').evaluate(el=>innerHeight-el.getBoundingClientRect().bottom>=16));
    await backThread.click();
    await mobile.waitForURL(url=>!url.searchParams.has('t'));
    await editor(mobile).waitFor(timeout);
    await mobile.goForward();
    await mobile.waitForURL(/\?t=\d+$/);
    await backThread.click();
    await editor(mobile).waitFor(timeout);
    await mobileMore.click();
    await mobile.touchscreen.tap(170,82);
    await mobileMenu.waitFor({state:'hidden',...timeout});
    const mobileNav=mobile.locator('#mobile-sidebar');
    const sidebarMotion=await mobileNav.evaluate(trigger=>{
        const sidebar=document.querySelector('#workspace-sidebar');
        trigger.click();
        const slide=sidebar.getAnimations().find(animation=>animation.transitionProperty==='translate');
        return slide?.effect.getKeyframes().map(frame=>frame.translate);
    });
    assert.equal(parseFloat(sidebarMotion?.[0]),-390);
    await mobile.waitForFunction(()=>document.querySelector('#workspace-sidebar').getBoundingClientRect().right===innerWidth);
    const exitMotion=await mobileNav.evaluate(trigger=>{
        const sidebar=document.querySelector('#workspace-sidebar');
        trigger.click();
        const slide=sidebar.getAnimations().find(animation=>animation.transitionProperty==='translate');
        return {inert:sidebar.inert,translate:slide?.effect.getKeyframes().at(-1).translate};
    });
    assert.equal(exitMotion.inert,true);
    assert.equal(parseFloat(exitMotion.translate),-390);
    await mobile.locator('.sidebar').waitFor({state:'hidden',...timeout});
    await mobileNav.click();
    assert.equal(await mobile.locator('#sidebar-groups button.side-add[data-do=dms]').count(),0);
    assert.equal(await mobile.locator('#sidebar-groups .side-heading [data-do=dms]').count(),1);
    await mobile.locator('.sidebar-activity').click();
    await mobile.getByRole('heading',{name:'Activity',exact:true}).waitFor(timeout);
    await mobile.locator('.sidebar').waitFor({state:'hidden',...timeout});
    assert.ok(await mobile.locator('#panel-page').evaluate(el=>el.scrollWidth<=el.clientWidth));
    await openRole(mobile,'Search workspace').click();
    await mobile.getByRole('searchbox').waitFor(timeout);
    await mobile.keyboard.press('Escape');
    await openRole(mobile,'Profile menu').click();
    await openRole(mobile,'Preferences').click();
    const prefsURL=base+`/app/${workspaceKey}/preferences/`;
    await mobile.waitForURL(prefsURL+'profile');
    assert.ok(await mobile.locator('.preferences-page .panel-heading').evaluate(el=>
        el.querySelector('p').getBoundingClientRect().top >= el.querySelector('h1').getBoundingClientRect().bottom));
    const tabRequest=mobile.waitForRequest(request=>
        new URL(request.url()).pathname===`/w/${ws}/preferences/appearance` && request.method()==='GET');
    const appearanceTab=mobile.locator('[data-preference-tab=appearance]');
    const preferenceScroll=await appearanceTab.evaluate(el=>{
        el.scrollIntoView({block:'nearest',inline:'center'});
        return el.parentElement.scrollLeft;
    });
    assert.ok(preferenceScroll>0);
    await appearanceTab.click();
    await tabRequest;
    await mobile.waitForURL(prefsURL+'appearance');
    assert.equal(await appearanceTab.evaluate(el=>el.parentElement.scrollLeft),preferenceScroll);
    await mobile.goBack();
    await mobile.getByLabel('Display name',{exact:true}).waitFor(timeout);
    assert.equal(await appearanceTab.evaluate(el=>el.parentElement.scrollLeft),preferenceScroll);
    await mobile.goForward();
    await mobile.getByLabel('Color scheme').selectOption('dark');
    await openRole(mobile,'Save preferences').click();
    await mobile.waitForFunction(()=>document.documentElement.dataset.theme==='dark',{},timeout);
    await mobile.goto(prefsURL+'accessibility');
    const reduceAnimation=mobile.getByRole('checkbox',{name:'Reduce animation',exact:true});
    await reduceAnimation.check();
    await openRole(mobile,'Save preferences').click();
    await mobile.waitForFunction(()=>document.documentElement.dataset.motion==='true',{},timeout);
    await mobile.reload();
    assert.equal(await reduceAnimation.isChecked(),true);
    assert.equal(await mobile.locator('#dialog').evaluate(el=>getComputedStyle(el).transitionProperty),'none');
    await reduceAnimation.uncheck();
    await openRole(mobile,'Save preferences').click();
    await mobile.waitForFunction(()=>document.documentElement.dataset.motion==='false',{},timeout);
    await mobile.emulateMedia({reducedMotion:'reduce'});
    assert.equal(await mobile.locator('#dialog').evaluate(el=>getComputedStyle(el).transitionProperty),'none');
    assert.equal(await mobile.locator('.preference-content').evaluate(el=>getComputedStyle(el).animationName),'none');
    await mobile.emulateMedia({reducedMotion:'no-preference'});
    await mobile.goto(base+`/app/${workspaceKey}/channel/${channel}-general`);
    await openRole(mobile,'general').click();
    await mobile.locator('#drawer').getByText('Public channel',{exact:true}).waitFor(timeout);
    const mobileConversation=mobile.getByRole('region',{name:'Conversation',exact:true});
    const markRead=mobileConversation.getByRole('button',{name:'Mark as read',exact:true});
    assert.ok((await markRead.boundingBox()).height>=44);
    await markRead.click();
    await mobile.getByText('Conversation marked as read.',{exact:true}).waitFor(timeout);
    await mobile.locator('#drawer [data-do=close-drawer]').click();
    await mobile.locator('#mobile-sidebar').click();
    assert.equal(await mobile.locator('.sidebar').isVisible(),true);
    await mobile.locator('.new-chat').click();
    await mobile.locator('#conversation').getByRole('heading',{name:'New direct message'}).waitFor(timeout);
    await mobile.locator('.sidebar').waitFor({state:'hidden',...timeout});
    await mobileRecipient.fill('Browser Member');
    await mobile.getByRole('option',{name:/Browser Member/}).tap();
    await message(mobile,'One-to-one history survives closing');
    assert.ok(await mobile.locator('#composer .cm-content').isVisible());
    await mobile.goBack();
    await mobile.getByRole('heading',{name:'general',level:1}).waitFor(timeout);
    await mobile.goForward();
    await mobile.locator('#conversation').getByRole('heading',{name:'New direct message'}).waitFor(timeout);
    await openRole(mobile,'Cancel').click();
    await mobile.getByRole('heading',{name:'general',level:1}).waitFor(timeout);
    await mobile.locator('#mobile-sidebar').click();
    await mobile.getByRole('link',{name:'browser-lab',exact:true}).click();
    await mobile.locator('.sidebar').waitFor({state:'hidden',...timeout});
    assert.equal(await mobile.locator('#mobile-sidebar').getAttribute('aria-expanded'),'false');
    assert.equal(await mobile.evaluate(()=>document.documentElement.scrollWidth<=window.innerWidth),true);
    if (process.env.CHAT_SCREENSHOTS) {
        await mobile.screenshot({path:'build/chat-mobile.png'});
        await owner.goto(base+'/?w='+ws+'&c='+channel);
        await owner.locator('#timeline .message').first().waitFor(timeout);
        await owner.screenshot({path:'build/chat-tested-desktop.png'});
    }
    await mobile.evaluate(async()=>{await navigator.serviceWorker.ready;});
    await mobile.waitForFunction(()=>navigator.serviceWorker.controller);
    const devtools=await mobile.context().newCDPSession(mobile);
    const manifest=await devtools.send('Page.getAppManifest');
    assert.equal(JSON.parse(manifest.data).display,'standalone');
    await mobile.route('**/messages/send',route=>route.abort('failed'),{times:1});
    await post(mobile,'Discard this failed mobile send');
    const mobileFailed=mobile.locator('#timeline [data-delivery=failed]').filter({hasText:'Discard this failed mobile send'});
    const mobileRecovery=mobileFailed.getByRole('group',{name:'Message delivery actions'});
    for (const name of ['Retry','Discard']) {
        const button=mobileRecovery.getByRole('button',{name,exact:true});
        await button.waitFor(timeout);
        const {width,height}=await button.boundingBox();
        assert.ok(width>=44 && height>=44);
    }
    await mobileRecovery.getByRole('button',{name:'Discard'}).tap();
    await mobileFailed.waitFor({state:'detached',...timeout});
    await mobile.context().setOffline(true);
    await mobile.reload();
    await mobile.getByRole('heading',{name:'You’re offline.'}).waitFor(timeout);
    await mobile.context().setOffline(false);
    await Promise.all([
        mobile.waitForEvent('websocket',timeout),
        mobile.getByRole('link',{name:'Try again'}).click(),
    ]);
    await mobile.getByRole('heading',{name:'general',exact:true}).waitFor(timeout);
    await mobile.locator('#mobile-sidebar').click();
    await openRole(mobile,'Recent chats').click();
    const mobileRecent=mobile.getByRole('dialog',{name:'Recent chats'});
    await mobileRecent.getByRole('link',{name:/browser-lab/}).click();
    await mobile.getByRole('heading',{name:'browser-lab',level:1}).waitFor(timeout);
    await mobile.locator('.sidebar').waitFor({state:'hidden',...timeout});
    await owner.goto(base+'/?w='+ws+'&c='+channel);
    await owner.getByRole('heading',{name:'general',level:1}).waitFor(timeout);
    await owner.locator('[data-do=channel-members]').click();
    const members=owner.getByRole('dialog',{name:'Channel members'});
    await members.locator('.channel-member-list').waitFor(timeout);
    await members.getByText('Add teammates',{exact:true}).click();
    await members.getByRole('searchbox',{name:'Find someone to add'}).waitFor(timeout);
    if (process.env.CHAT_SCREENSHOTS) await owner.screenshot({path:'build/chat-members-v030.png'});
    await members.getByRole('button',{name:'Close',exact:true}).click();

    await openRole(owner,'DMs').click();
    await recipient.waitFor(timeout);
    if (process.env.CHAT_SCREENSHOTS) await owner.screenshot({path:'build/chat-dm-v030.png'});
    await openRole(owner,'Cancel').click();
    await editor(owner).waitFor(timeout);

    await openRole(owner,'Profile menu').click();
    await openRole(owner,'Preferences').click();
    await owner.getByRole('heading',{name:'Preferences'}).waitFor(timeout);
    await json(member,`/w/${ws}/account/profile`,{first_name:'Browser',last_name:'Member',display_name:'Member alias'});
    const displayName=owner.getByLabel('Display name',{exact:true});
    await displayName.fill('  MEMBER ALIAS  ');
    const bio=owner.getByLabel('About me',{exact:true});
    await bio.fill('Docs https://example.test/playbook');
    assert.match(await owner.locator('[data-bio-count]').textContent(),/^34 \/ 600$/);
    const avatar=owner.locator('[data-avatar-upload]');
    await avatar.setInputFiles('pwa/public/social-preview.jpg');
    await owner.waitForFunction(()=>document.querySelector('.profile-photo img')?.naturalWidth === 320,null,timeout);
    assert.equal(await displayName.inputValue(),'  MEMBER ALIAS  ');
    assert.equal(await owner.locator('#display-name-error').count(),0);
    await openRole(owner,'Save profile').click();
    const nameError=owner.locator('#display-name-error');
    await nameError.waitFor(timeout);
    assert.match(await nameError.textContent(),/Choose a different name or ask the person using it to change theirs/);
    assert.equal(await displayName.getAttribute('aria-describedby'),'display-name-error');
    await owner.waitForFunction(()=>document.activeElement?.getAttribute('name')==='display_name',null,timeout);
    assert.equal(await bio.inputValue(),'Docs https://example.test/playbook');
    await displayName.fill('Studio admin');
    await nameError.waitFor({state:'hidden',...timeout});
    const profileSave=owner.waitForResponse(response=>new URL(response.url()).pathname.endsWith('/account/profile') &&
        response.request().method()==='POST');
    await openRole(owner,'Save profile').click();
    const savedProfile=await profileSave;
    assert.equal(savedProfile.status(),200);
    assert.match(savedProfile.headers()['content-type'],/^application\/json/);
    await owner.getByText('Preferences saved.',{exact:true}).waitFor(timeout);
    await owner.locator('[data-preference-tab=appearance]').click();
    await owner.getByLabel('Font',{exact:true}).selectOption('geist');
    await owner.getByRole('radio',{name:'Teal',exact:true}).check();
    await owner.getByLabel('Add a subtle gradient to the workspace header and sidebar').check();
    await openRole(owner,'Save preferences').click();
    await owner.waitForFunction(()=>document.documentElement.dataset.font==='geist' && document.documentElement.dataset.accent==='teal',{},timeout);
    assert.equal(await owner.locator('html').getAttribute('data-accent'),'teal');
    assert.match(await owner.locator('.top').evaluate(el=>getComputedStyle(el).backgroundImage),/^linear-gradient/);
    assert.equal(await member.locator('html').getAttribute('data-accent'),'harbor');
    await owner.reload();
    await owner.getByRole('radio',{name:'Teal',exact:true}).waitFor(timeout);
    assert.equal(await owner.getByLabel('Add a subtle gradient to the workspace header and sidebar').isChecked(),true);
    assert.equal(await owner.locator('#top-search').evaluate(el=>{
        const {left,right}=el.getBoundingClientRect();
        return Math.abs((left+right)/2-window.innerWidth/2)<2;
    }),true);
    if (process.env.CHAT_SCREENSHOTS) await owner.screenshot({path:'build/chat-preferences-v030.png'});
    await owner.locator('[data-preference-tab=notifications]').click();
    await owner.locator('[data-account=notifications] .preference-check').first().waitFor(timeout);
    assert.equal(await owner.locator('[data-account=notifications] .preference-check').evaluateAll(labels=>
        labels.length===3 && labels.every(label=>{
            const check=label.querySelector('input').getBoundingClientRect();
            const text=label.querySelector('span').getBoundingClientRect();
            return check.width===16 && text.left-check.right<15 && text.right<=label.getBoundingClientRect().right;
        })
    ),true);
    await owner.locator('[data-preference-tab=messages]').click();
    const messageSize=owner.getByLabel('Message text size');
    assert.equal(await messageSize.inputValue(),'standard');
    await messageSize.selectOption('large');
    await owner.getByLabel('Message timestamps').selectOption('relative');
    const avatarPreference=owner.getByLabel('Show message avatars',{exact:true});
    const mobileAvatars=owner.getByLabel('Hide message avatars on mobile',{exact:true});
    const compactPreference=owner.getByLabel('Use compact spacing between messages',{exact:true});
    const mobileCompact=owner.getByLabel('Use compact spacing only on mobile',{exact:true});
    assert.equal(await avatarPreference.isChecked(),true);
    assert.equal(await mobileAvatars.isVisible(),true);
    assert.equal(await mobileCompact.isVisible(),false);
    await avatarPreference.uncheck();
    assert.equal(await mobileAvatars.isVisible(),false);
    await openRole(owner,'Choose quick reaction 3').click();
    await owner.getByRole('searchbox',{name:'Search emoji'}).fill('red apple');
    await openRole(owner,'red apple').click();
    await openRole(owner,'Save preferences').click();
    await owner.waitForFunction(()=>document.documentElement.dataset.messageSize==='large',{},timeout);
    const savedMessagePreferences=(await json(owner,'/state')).me;
    assert.equal(savedMessagePreferences.reaction_3,'🍎');
    assert.equal(savedMessagePreferences.show_message_avatars,0);
    assert.equal((await json(member,`/w/${ws}/state`)).me.show_message_avatars,1);
    await owner.reload();
    await avatarPreference.waitFor(timeout);
    assert.equal(await avatarPreference.isChecked(),false);
    await openRole(owner,'Home').click();
    const timelineAvatar=owner.locator('#timeline .author-avatar').first();
    await timelineAvatar.waitFor({state:'attached',...timeout});
    assert.equal(await timelineAvatar.isVisible(),false);
    assert.equal(await owner.locator('#profile-toggle .avatar').isVisible(),true);
    await owner.goto(base+`/app/${workspaceKey}/preferences/messages`);
    await avatarPreference.check();
    await mobileAvatars.check();
    await compactPreference.check();
    await mobileCompact.check();
    await openRole(owner,'Save preferences').click();
    await owner.waitForFunction(()=>document.documentElement.dataset.compactMobileOnly==='true',{},timeout);
    await owner.reload();
    await mobileCompact.waitFor(timeout);
    assert.equal(await mobileCompact.isChecked(),true);
    assert.equal(await mobileAvatars.isChecked(),true);
    await openRole(owner,'Home').click();
    await timelineAvatar.waitFor(timeout);
    const messageRow=timelineAvatar.locator('..');
    const readingSize=()=>messageRow.locator('.message-body').evaluate(el=>getComputedStyle(el).fontSize);
    assert.equal(await readingSize(),'18px');
    assert.notEqual(await messageRow.evaluate(el=>getComputedStyle(el).paddingTop),'4px');
    const desktopViewport=owner.viewportSize();
    await owner.setViewportSize({width:390,height:780});
    assert.equal(await timelineAvatar.isVisible(),false);
    assert.equal(await messageRow.evaluate(el=>getComputedStyle(el).paddingTop),'4px');
    assert.equal(await readingSize(),'17px');
    await owner.setViewportSize(desktopViewport);
    await owner.goto(base+`/app/${workspaceKey}/preferences/messages`);
    await mobileAvatars.uncheck();
    await compactPreference.uncheck();
    await openRole(owner,'Save preferences').click();
    await owner.waitForFunction(()=>document.documentElement.dataset.compact==='false',{},timeout);
    await owner.locator('[data-preference-tab=status]').click();
    await owner.locator('[data-status-emoji="🎧"]').click();
    await owner.getByLabel('Clear after').selectOption('604800');
    await owner.getByLabel('Snooze notifications until my status clears').check();
    await openRole(owner,'Save status').click();
    await owner.locator('#profile-toggle .avatar-status-badge').getByText('🎧').waitFor(timeout);
    await owner.locator('#activity-button').click();
    await openRole(owner,'Resume notifications').waitFor(timeout);
    await openRole(owner,'Resume notifications').click();
    await openRole(owner,'Snooze notifications').click();
    await owner.getByLabel('Snooze for').selectOption('3600');
    await openRole(owner,'Snooze').click();
    await owner.locator('.activity-snoozed').waitFor(timeout);
    await owner.reload();
    await openRole(owner,'Resume notifications').click();
    await openRole(owner,'Snooze notifications').waitFor(timeout);
    await openRole(owner,'Profile menu').click();
    await openRole(owner,'Set status and availability').click();
    await owner.locator('#profile-toggle .avatar-status-badge').getByText('🎧').waitFor(timeout);
    await owner.locator('[data-preference-tab=advanced]').click();
    await owner.getByLabel('Show the formatting toolbar above message fields').uncheck();
    await openRole(owner,'Save preferences').click();
    await owner.waitForFunction(()=>document.documentElement.dataset.format==='false',{},timeout);
    assert.equal(await owner.evaluate(()=>{
        const event=new Event('beforeinstallprompt',{cancelable:true});
        event.prompt=async()=>{ window.chatInstallPrompted=true; };
        return window.dispatchEvent(event);
    }),true);
    await openRole(owner,'Profile menu').click();
    await openRole(owner,'Install Super Simple Chat').click();
    await owner.waitForFunction(()=>window.chatInstallPrompted,{},timeout);
    await owner.locator('.rail [data-do=chat]').click();
    assert.equal(await owner.locator('.composer-format').isVisible(),false);
    const scheduleOptions=owner.locator('#composer .schedule-options');
    const scheduleTrigger=openRole(owner,'Schedule send options');
    await writeEditor(editor(owner),'Quick scheduling fixture');
    await scheduleTrigger.click();
    assert.equal(await scheduleOptions.getByRole('button').count(),2);
    const quickSchedule=scheduleOptions.getByRole('button',{name:/^(Tomorrow|Monday) at /});
    await quickSchedule.focus();
    await owner.keyboard.press('Escape');
    await scheduleOptions.waitFor({state:'hidden',...timeout});
    assert.equal(await scheduleTrigger.evaluate(el=>el===document.activeElement),true);
    await scheduleTrigger.press('Enter');
    const lostResponse='**/scheduled';
    await owner.route(lostResponse,async route=>{
        if (route.request().method()!=='POST') return route.fallback();
        await route.fetch();
        await route.abort();
    });
    const presetRequest=owner.waitForRequest(request=>request.method()==='POST' && request.url().endsWith('/scheduled'));
    await quickSchedule.click();
    const firstSchedule=(await presetRequest).postDataJSON();
    const {due,body}=firstSchedule;
    await owner.getByText('Failed to fetch',{exact:true}).waitFor(timeout);
    await owner.unroute(lostResponse);
    assert.equal(await owner.locator('#message-body').inputValue(),body);
    assert.equal(await scheduleTrigger.evaluate(el=>el===document.activeElement),true);
    await scheduleTrigger.press('Enter');
    const retryRequest=owner.waitForRequest(request=>request.method()==='POST' && request.url().endsWith('/scheduled'));
    await quickSchedule.click();
    assert.deepEqual((await retryRequest).postDataJSON(),firstSchedule);
    assert.equal(body,'Quick scheduling fixture');
    const expectedSendTime=await owner.evaluate(()=>{
        const date=new Date();
        date.setDate(date.getDate()+(date.getDay()===5?3:date.getDay()===6?2:1));
        date.setHours(9,0,0,0);
        return date.getTime()/1000;
    });
    assert.equal(due,expectedSendTime);
    const inline=owner.locator('#conversation-scheduled');
    const quickScheduled=inline.getByText('Quick scheduling fixture',{exact:true});
    await quickScheduled.waitFor(timeout);
    assert.equal(await quickScheduled.count(),1);
    await owner.waitForFunction(()=>document.querySelector('#message-body')?.value==='',null,timeout);
    assert.equal(await owner.getByRole('dialog',{name:'Schedule message'}).isVisible(),false);
    await inline.getByRole('button',{name:'Cancel',exact:true}).click();
    await owner.getByRole('dialog',{name:'Cancel scheduled message'}).getByRole('button',{name:'Cancel message',exact:true}).click();
    await inline.waitFor({state:'hidden',...timeout});
    await writeEditor(editor(owner),'Do not send this now **formatted**\n\n```json\n{"ready":true}\n```');
    await owner.locator('#composer .markup-bold').filter({hasText:'formatted'}).waitFor(timeout);
    await owner.locator('#composer .markup-code').filter({hasText:'{"ready":true}'}).waitFor(timeout);
    await scheduleTrigger.click();
    await scheduleOptions.getByRole('button',{name:'Custom…'}).click();
    const scheduling=owner.getByRole('dialog',{name:'Schedule message'});
    const tomorrowPreset=scheduling.getByRole('button',{name:/Tomorrow at/});
    const customDate=scheduling.getByLabel('Date',{exact:true});
    const customTime=scheduling.getByLabel('Time',{exact:true});
    await tomorrowPreset.click();
    assert.equal(await tomorrowPreset.getAttribute('aria-pressed'),'true');
    assert.equal(await customTime.inputValue(),'09:00');
    const plannedDate=await customDate.inputValue();
    await customTime.fill('11:30');
    assert.equal(await tomorrowPreset.getAttribute('aria-pressed'),'false');
    await scheduling.getByRole('button',{name:'Schedule send'}).click();
    await owner.getByText('Message scheduled.',{exact:true}).waitFor(timeout);
    await scheduling.waitFor({state:'hidden',...timeout});
    await inline.locator('.message-body strong').filter({hasText:'formatted'}).waitFor(timeout);
    await inline.locator('pre code').filter({hasText:'{"ready":true}'}).waitFor(timeout);
    await inline.getByText('Scheduled',{exact:true}).waitFor(timeout);
    const scheduledTime=await inline.locator('time').getAttribute('data-local-time');
    const composerForm=owner.locator('#composer');
    const saveScheduled=composerForm.getByRole('button',{name:'Save scheduled message',exact:true});
    await writeEditor(editor(owner),'Keep this unsent draft');
    await inline.getByRole('button',{name:'Edit',exact:true}).click();
    await saveScheduled.waitFor(timeout);
    await owner.locator('#dialog').waitFor({state:'hidden',...timeout});
    await owner.waitForFunction(()=>document.querySelector('#composer .cm-content')===document.activeElement,null,timeout);
    assert.match(await owner.locator('#message-body').inputValue(),/\*\*formatted\*\*/);
    await writeEditor(editor(owner),'Abandoned changes');
    await composerForm.getByRole('button',{name:'Discard scheduled edits'}).click();
    assert.equal(await owner.locator('#message-body').inputValue(),'Keep this unsent draft');
    await inline.locator('.message-body strong').filter({hasText:'formatted'}).waitFor(timeout);
    await inline.getByRole('button',{name:'Edit',exact:true}).click();
    await saveScheduled.waitFor(timeout);
    await writeEditor(editor(owner),'Updated scheduled text');
    await saveScheduled.click();
    await inline.getByText('Updated scheduled text',{exact:true}).waitFor(timeout);
    await saveScheduled.waitFor({state:'hidden',...timeout});
    assert.equal(await inline.locator('time').getAttribute('data-local-time'),scheduledTime);
    assert.equal(await owner.locator('#message-body').inputValue(),'Keep this unsent draft');

    const scheduleRoute=`/w/${ws}/c/${channel}`;
    const scheduledParent=(await json(owner,scheduleRoute+'/messages/send',{body:'Parent for scheduled reply'})).id;
    const scheduledReply=(await json(owner,scheduleRoute+'/scheduled',{
        body:'Scheduled reply fixture',thread:scheduledParent,due:Number(scheduledTime),nonce:'browser-scheduled-reply',
    })).id;
    await openRole(owner,'Profile menu').click();
    await openRole(owner,'Scheduled messages').click();
    const scheduledPanel=owner.locator('#panel-page');
    await scheduledPanel.locator('.scheduled-message').filter({hasText:'Scheduled reply fixture'}).getByRole('button',{name:'Edit',exact:true}).click();
    const saveReply=thread.getByRole('button',{name:'Save scheduled message',exact:true});
    await saveReply.waitFor(timeout);
    await owner.locator('#dialog').waitFor({state:'hidden',...timeout});
    assert.equal(await thread.locator('textarea[name=body]').inputValue(),'Scheduled reply fixture');
    await writeEditor(replyField,'Updated scheduled reply');
    await thread.getByRole('button',{name:'Change time',exact:true}).click();
    const changeTime=owner.getByRole('dialog',{name:'Change send time'});
    assert.equal(await changeTime.getByLabel('Date',{exact:true}).inputValue(),plannedDate);
    assert.equal(await changeTime.getByLabel('Time',{exact:true}).inputValue(),'11:30');
    await changeTime.getByLabel('Time',{exact:true}).fill('12:30');
    await changeTime.getByRole('button',{name:'Use this time',exact:true}).click();
    await changeTime.waitFor({state:'hidden',...timeout});
    await saveReply.click();
    await owner.locator('#thread-scheduled').getByText('Updated scheduled reply',{exact:true}).waitFor(timeout);
    const updatedReply=await json(owner,`/w/${ws}/scheduled/${scheduledReply}?data=1`);
    assert.equal(updatedReply.due,Number(scheduledTime)+3600);
    assert.equal(updatedReply.thread_id,scheduledParent);

    await openRole(owner,'Profile menu').click();
    await openRole(owner,'Scheduled messages').click();
    for (const body of ['Updated scheduled text','Updated scheduled reply']) {
        await scheduledPanel.locator('.scheduled-message').filter({hasText:body}).getByRole('button',{name:'Cancel',exact:true}).click();
        await owner.getByRole('dialog',{name:'Cancel scheduled message'}).getByRole('button',{name:'Cancel message',exact:true}).click();
        await scheduledPanel.getByText(body,{exact:true}).waitFor({state:'hidden',...timeout});
    }
    await scheduledPanel.getByText('No messages are scheduled.',{exact:true}).waitFor(timeout);

    await owner.goto(base+'/?w='+ws+'&c='+channel);
    await post(owner,'Display preferences fixture');
    const relativeMessage=await message(owner,'Display preferences fixture');
    assert.match(await relativeMessage.locator('time').textContent(),/now|ago/);
    assert.doesNotMatch(await relativeMessage.locator('time').evaluate(node=>getComputedStyle(node).fontFamily),/mono/i);
    await relativeMessage.locator('.quick-reactions').getByRole('button',{name:'🍎',exact:true}).count().then(count=>assert.equal(count,1));
    await writeEditor(editor(owner),'Pipeline update @Browser Member');
    await owner.locator('.mention-menu [data-mention]').first().waitFor(timeout);
    await openRole(owner,'Send message').click();
    const mention=(await message(owner,'Pipeline update')).getByRole('button',{name:'@Browser Member',exact:true});
    await mention.click();
    const contact=owner.getByRole('dialog',{name:'Browser Member'});
    await contact.getByRole('heading',{name:'Browser Member'}).waitFor(timeout);
    await contact.getByRole('link',{name:'View profile',exact:true}).click();
    await owner.locator('#panel-page').getByRole('heading',{name:'Browser Member',exact:true,level:1}).waitFor(timeout);
    await owner.locator('#panel-page').getByRole('button',{name:'Message',exact:true}).click();
    await message(owner,'One-to-one history survives closing');
    await closeDm();
    await owner.locator(`#sidebar-groups [data-channel="${dm}"]`).waitFor({state:'detached',...timeout});
    await openRole(owner,'DMs').click();
    await chooseRecipient('Browser Member');
    await openRole(owner,'Open conversation').click();
    await message(owner,'One-to-one history survives closing');
    const bell=member.locator('#activity-button');
    await bell.locator('[data-activity-count]').waitFor(timeout);
    await bell.click();
    await member.locator('#panel-page').getByText(/Pipeline update/).waitFor(timeout);
    await setBackground(member,true);
    await post(owner,'Fresh background activity');
    await member.locator('.activity-page').getByText('Fresh background activity',{exact:true}).waitFor(timeout);
    await setBackground(member,false);
    await member.locator('#panel-page [data-activity-id]').filter({hasText:'Pipeline update'}).click();
    await message(member,'Pipeline update');
    await member.context().grantPermissions(['notifications']);
    await member.evaluate(async()=>{ await navigator.serviceWorker.ready; });
    const pushSession=await member.context().newCDPSession(member);
    const registrations=once(pushSession,'ServiceWorker.workerRegistrationUpdated');
    await pushSession.send('ServiceWorker.enable');
    const [{registrations:workers}]=await registrations;
    const worker=workers.find(registration=>registration.scopeURL===base+'/' && !registration.isDeleted);
    assert.ok(worker,'Chat has an active service worker registration');
    await pushSession.send('ServiceWorker.deliverPushMessage',{
        origin:base,registrationId:worker.registrationId,
        data:JSON.stringify({title:'Chat fixture',body:'One coalesced update',count:2}),
    });
    await member.waitForFunction(async()=>{
        const registration=await navigator.serviceWorker.ready;
        const notices=await registration.getNotifications({tag:'chat-activity'});
        return notices.length===1 && notices[0].title==='Chat fixture' && notices[0].body==='One coalesced update' &&
            !notices[0].actions.length;
    },null,timeout);
    await pushSession.send('ServiceWorker.deliverPushMessage',{
        origin:base,registrationId:worker.registrationId,
        data:JSON.stringify({test:true,title:'Super Simple Chat',body:'Push notifications are working on this device.'}),
    });
    await member.waitForFunction(async()=>{
        const registration=await navigator.serviceWorker.ready;
        const [test]=await registration.getNotifications({tag:'chat-push-test'});
        return test?.data.test && test.body==='Push notifications are working on this device.' &&
            (await registration.getNotifications({tag:'chat-activity'})).length===1;
    },null,timeout);
    const dmRoute=`/w/${ws}/c/${dm}`;
    const replyRoot=(await json(owner,dmRoute+'/messages/send',{body:'Push reply source'})).id;
    const replyActivity=(await json(member,'/activity')).find(row=>row.message_id===replyRoot).id;
    await pushSession.send('ServiceWorker.deliverPushMessage',{
        origin:base,registrationId:worker.registrationId,
        data:JSON.stringify({body:'Push reply source',count:1,workspace:workspaceKey,activity:replyActivity,reply:true}),
    });
    const replyData=await member.evaluate(async ({activity,deadlineMs})=>{
        const registration=await navigator.serviceWorker.ready;
        const deadline=performance.now()+deadlineMs;
        do {
            const [notice]=await registration.getNotifications({tag:'chat-activity'});
            const data=notice?.data;
            if (data?.activity===activity && data.replyNonce &&
                notice.actions.some(action=>action.action==='reply' && action.type==='text')) return data;
            await new Promise(resolve=>setTimeout(resolve,50));
        } while (performance.now()<deadline);
        throw new Error('Timed out waiting for the reply notification');
    },{activity:replyActivity,deadlineMs:timeout.timeout});
    const activeWorker=member.context().serviceWorkers().find(serviceWorker=>serviceWorker.url()===base+'/sw.js');
    assert.ok(activeWorker);
    // Headless Chromium can deliver the push but has no system notification UI to type into.
    await activeWorker.evaluate(async data=>{
        const notices=await self.registration.getNotifications({tag:'chat-activity'});
        const notification=notices.find(notice=>notice.data?.replyNonce===data.replyNonce);
        let complete;
        const click=Object.assign(new Event('notificationclick'),{
            notification:{data,close() { notification?.close(); }},
            action:'reply',
            reply:'Sent from a push',
            waitUntil(promise) { complete=promise; },
        });
        self.dispatchEvent(click);
        await complete;
    },replyData);
    const inlineThread=await json(owner,dmRoute+`/timeline?data=1&thread=${replyRoot}`);
    assert.ok(inlineThread.messages.some(row=>row.body==='Sent from a push' && row.user_id===memberId));
    await member.goto(base+`/app/${workspaceKey}/preferences/notifications`);
    const sound=member.getByLabel('Message sound when chat is in the background');
    await sound.selectOption('glass');
    await trackNotificationAudio(member);
    await openRole(member,'Play preview').click();
    await member.waitForFunction(()=>window.fixtureSoundStarts===2,null,timeout);
    await openRole(member,'Save preferences').click();
    await member.getByText('Preferences saved.',{exact:true}).waitFor(timeout);
    assert.equal((await json(member,`/w/${ws}/state`)).me.message_sound,'glass');
    await member.bringToFront();
    await json(owner,dmRoute+'/messages/send',{body:'The app has focus for this message'});
    await member.locator('#activity-button').click();
    await member.locator('#panel-page').getByText('The app has focus for this message').waitFor(timeout);
    assert.equal(await member.evaluate(()=>window.fixtureSoundStarts),2);
    await setBackground(member,true);
    await json(owner,dmRoute+'/messages/send',{body:'A DM plays Sea Glass in the background'});
    await member.waitForFunction(()=>window.fixtureSoundStarts===4,null,timeout);
    await setBackground(member,false);
    await json(member,'/account/profile',{first_name:'Browser',last_name:'Member',display_name:'Member alias'});
    await owner.goto(base+`/app/${workspaceKey}/preferences/messages`);
    await owner.getByLabel('Prefer display names throughout Super Simple Chat').check();
    await openRole(owner,'Save preferences').click();
    const aliasLink=owner.locator('#sidebar-groups').getByRole('link',{name:'Member alias',exact:true});
    await aliasLink.click();
    await owner.getByRole('heading',{name:'Member alias',exact:true,level:1}).waitFor(timeout);
    assert.equal(await owner.locator('#channel-topic').textContent(),'(Browser Member) · Direct message');

    const shared=(await json(owner,endpoint+'/channel',{name:'resource-room',topic:'Membership and files'})).id;
    await member.goto(base+`/app/${workspaceKey}/channel/${shared}-resource-room`);
    const joinBanner=member.locator('#channel-preview');
    await joinBanner.getByText('You’re previewing #resource-room').waitFor(timeout);
    assert.equal(await member.locator('#composer').isVisible(),false);
    assert.equal(await member.locator(`#sidebar-groups [data-channel="${shared}"]`).count(),0);
    await joinBanner.getByRole('button',{name:'Join channel'}).click();
    await member.locator(`#sidebar-groups [data-channel="${shared}"]`).waitFor(timeout);
    await member.locator('#composer').waitFor(timeout);
    await member.locator('#timeline .system-message').getByText('Joined #resource-room.',{exact:true}).waitFor(timeout);
    await member.getByRole('button',{name:'Add bookmark',exact:true}).click();
    let bookmark=member.getByRole('dialog',{name:'Add to bookmarks'});
    await bookmark.getByLabel('Type').selectOption('folder');
    await bookmark.getByLabel('Title').fill('Onboarding');
    await bookmark.getByRole('button',{name:'Save',exact:true}).click();
    const folder=member.locator('.bookmark-folder').filter({hasText:'Onboarding'});
    await folder.locator('summary').click();
    await folder.getByRole('button',{name:'Add bookmark to folder'}).click();
    bookmark=member.getByRole('dialog',{name:'Add to bookmarks'});
    await bookmark.getByLabel('URL').fill('https://example.com/handbook');
    await bookmark.getByLabel('Title').fill('Handbook');
    await bookmark.getByRole('button',{name:'Save',exact:true}).click();
    await folder.getByRole('link',{name:'Handbook'}).waitFor(timeout);
    await post(member,'Pin me for onboarding');
    const pinned=await message(member,'Pin me for onboarding');
    await pinned.hover();
    await pinned.getByRole('button',{name:'More message actions',exact:true}).click();
    await pinned.getByRole('button',{name:'Pin to channel'}).click();
    await member.locator('.pins-button').click();
    const pins=member.getByRole('dialog',{name:'Pinned messages'});
    await pins.getByText('Pin me for onboarding').waitFor(timeout);
    await pins.getByRole('button',{name:'View message'}).click();
    await owner.goto(base+`/app/${workspaceKey}/channel/${shared}-resource-room`);
    await owner.locator('#timeline').getByText('Pin me for onboarding',{exact:true}).waitFor(timeout);
    const attachment=owner.waitForResponse(response=>response.url().includes('/media') && response.status()===201,timeout);
    await owner.locator('#composer input[name=attachment]').setInputFiles({ name:'Welcome.txt',mimeType:'text/plain',buffer:Buffer.from('Welcome') });
    await attachment;
    await member.getByRole('button',{name:'Files',exact:true}).click();
    await member.locator('.files-page').getByRole('link',{name:'Welcome.txt'}).waitFor(timeout);
    await member.reload();
    await member.locator('.files-page').getByRole('link',{name:'Welcome.txt'}).waitFor(timeout);
    await member.locator('.files-page').getByRole('link',{name:'Welcome.txt'}).click();
    const viewer=member.locator('#attachment-viewer');
    await viewer.getByText('A preview is unavailable for this file.').waitFor(timeout);
    await writeEditor(viewer.getByRole('textbox',{name:'Reply to attachment'}),'We can use this file.');
    await viewer.getByRole('button',{name:'Send message',exact:true}).click();
    await viewer.locator('.attachment-thread-feed').getByText('We can use this file.').waitFor(timeout);
    const threadedUpload=member.waitForResponse(response=>response.url().includes('/media') && response.status()===201,timeout);
    const dataTransfer=await member.evaluateHandle(()=>{
        const transfer=new DataTransfer();
        transfer.items.add(new File(['Reply'],'Reply file.txt',{type:'text/plain'}));
        return transfer;
    });
    await viewer.locator('.composer').dispatchEvent('drop',{dataTransfer});
    await threadedUpload;
    await viewer.locator('.attachment-thread-feed').getByText('Reply file.txt').waitFor(timeout);
    await viewer.getByRole('button',{name:'Close preview'}).click();
    await member.locator('.files-page .shared-file').filter({hasText:'Welcome.txt'}).getByRole('link',{name:'View message'}).click();
    await member.locator('#timeline').getByText('Welcome.txt').waitFor(timeout);
    const imageData=await owner.evaluate(()=>{
        const canvas=document.createElement('canvas');
        canvas.width=360; canvas.height=180;
        const ctx=canvas.getContext('2d');
        ctx.fillStyle='#28a0d8';
        ctx.fillRect(0,0,360,180);
        return canvas.toDataURL('image/png').split(',')[1];
    });
    const previewFile={name:'Attachment preview.png',mimeType:'image/png',buffer:Buffer.from(imageData,'base64')};
    let releaseImage;
    const imageGate=new Promise(resolve=>{releaseImage=resolve;});
    const attachmentURL=/\/files\/[\da-f]{32}$/;
    const holdImage=async route=>{
        if (route.request().resourceType()==='image') await imageGate;
        await route.continue();
    };
    await owner.route(attachmentURL,holdImage);
    await owner.locator('#composer input[name=attachment]').setInputFiles(previewFile);
    const imageCard=owner.locator('.message-attachment').filter({hasText:previewFile.name});
    const imageLink=imageCard.getByRole('link',{name:`Preview ${previewFile.name}`});
    await imageLink.waitFor(timeout);
    const previewId=(await imageLink.getAttribute('href')).split('/').at(-1);
    const imageFrame=await imageLink.boundingBox();
    assert.equal(await imageLink.getAttribute('data-image-state'),'loading');
    assert.equal(await imageLink.locator('img').getAttribute('width'),'360');
    assert.equal(await imageLink.locator('img').getAttribute('height'),'180');
    assert.ok(Math.abs(imageFrame.width/imageFrame.height-2)<.025);
    await owner.emulateMedia({reducedMotion:'reduce'});
    assert.equal(await imageLink.evaluate(link=>getComputedStyle(link,'::before').animationName),'none');
    await owner.emulateMedia({reducedMotion:'no-preference'});
    releaseImage();
    await imageCard.locator('[data-image-state=ready]').waitFor(timeout);
    const readyFrame=await imageLink.boundingBox();
    assert.deepEqual([readyFrame.width,readyFrame.height],[imageFrame.width,imageFrame.height]);
    await owner.unroute(attachmentURL,holdImage);
    assert.equal(await imageCard.locator('.file-card').count(),1);
    assert.equal(await imageCard.locator('.file-icon').isVisible(),false);
    const imageDownload=owner.waitForEvent('download',timeout);
    await imageCard.getByRole('link',{name:`Download ${previewFile.name}`}).click();
    assert.equal((await imageDownload).suggestedFilename(),previewFile.name);
    await imageLink.press('Enter');
    const imageViewer=owner.getByRole('dialog',{name:previewFile.name});
    await imageViewer.getByRole('img',{name:previewFile.name}).evaluate(img=>img.decode(),null,timeout);
    await imageViewer.locator('.attachment-preview[data-image-state=ready]').waitFor(timeout);
    for (const [theme,accent,radius] of [['light','ocean','square'],['dark','rose','large'],['dark','harbor','full']]) {
        const appearance=await imageViewer.evaluate((dialog,{theme,accent,radius})=>{
            const root=document.documentElement;
            const original={theme:root.dataset.theme,accent:root.dataset.accent,radius:root.dataset.radius};
            Object.assign(root.dataset,{theme,accent,radius});
            const colors=document.createElement('span');
            colors.style.cssText='background:var(--soft);color:var(--text);border-color:var(--canvas)';
            dialog.append(colors);
            const expected=getComputedStyle(colors);
            const preview=getComputedStyle(dialog.querySelector('.attachment-preview'));
            const discussion=getComputedStyle(dialog.querySelector('.attachment-discussion'));
            const result=[preview.backgroundColor===expected.backgroundColor,discussion.backgroundColor===expected.borderTopColor,
                discussion.color===expected.color,getComputedStyle(dialog).borderTopLeftRadius];
            colors.remove();
            Object.assign(root.dataset,original);
            return result;
        },{theme,accent,radius});
        assert.deepEqual(appearance,[true,true,true,{square:'0px',large:'22px',full:'26px'}[radius]]);
    }
    await owner.keyboard.press('Escape');
    await imageViewer.waitFor({state:'hidden',...timeout});
    assert.equal(await imageLink.evaluate(link=>document.activeElement===link),true);
    const uploadedMessage=owner.locator('#timeline .message').filter({hasText:previewFile.name});
    await uploadedMessage.hover();
    await uploadedMessage.getByRole('button',{name:'Reply in thread',exact:true}).click();
    await owner.locator('#thread-form input[name=attachment]').setInputFiles({...previewFile,name:'Image in thread.png'});
    await owner.locator('#thread-timeline .message-attachment').filter({hasText:'Image in thread.png'})
        .locator('[data-image-state=ready]').waitFor(timeout);
    await member.getByRole('button',{name:'Files',exact:true}).click();
    const imageInFiles=member.locator('.files-page').getByRole('link',{name:previewFile.name,exact:true});
    await imageInFiles.click();
    await viewer.locator('.attachment-preview[data-image-state=ready]').waitFor(timeout);
    await viewer.getByRole('button',{name:'Close preview'}).click();
    await owner.locator('#composer input[name=attachment]').setInputFiles({
        name:'Broken image.png',mimeType:'image/png',buffer:Buffer.from('not a PNG'),
    });
    const brokenCard=owner.locator('#timeline .message-attachment').filter({hasText:'Broken image.png'});
    await brokenCard.locator('[data-image-state=failed]').waitFor({state:'attached',...timeout});
    assert.equal(await brokenCard.locator('.attachment-image').isVisible(),false);
    assert.equal(await brokenCard.getByRole('link',{name:'Download Broken image.png'}).isVisible(),true);
    await brokenCard.getByTitle('Open Broken image.png',{exact:true}).click();
    await owner.getByRole('dialog',{name:'Broken image.png'}).getByRole('button',{name:'Retry preview'}).waitFor(timeout);
    await owner.keyboard.press('Escape');
    const resourceRoom=base+`/app/${workspaceKey}/channel/${shared}-resource-room`;
    const setImagePreviews=async enabled=>{
        await owner.goto(base+`/app/${workspaceKey}/preferences/messages`);
        await owner.getByLabel('Show image previews in conversations').setChecked(enabled);
        await openRole(owner,'Save preferences').click();
        await owner.waitForFunction(show=>document.documentElement.dataset.previews===String(show),enabled,timeout);
    };
    await setImagePreviews(false);
    const automaticRequests=[];
    const recordImage=request=>{
        if (request.resourceType()==='image' && attachmentURL.test(request.url())) automaticRequests.push(request.url());
    };
    owner.on('request',recordImage);
    await owner.goto(resourceRoom);
    await imageCard.getByRole('link',{name:`Download ${previewFile.name}`}).waitFor(timeout);
    assert.equal(await imageLink.isVisible(),false);
    assert.equal(await imageCard.locator('img[data-image-src]').getAttribute('src'),null);
    assert.deepEqual(automaticRequests,[]);
    owner.off('request',recordImage);
    execFileSync('python3',['-c',`import sqlite3,sys
with sqlite3.connect(sys.argv[1]) as db:
    db.execute('UPDATE files SET image_width=0,image_height=0,image_color=NULL WHERE public_id=?',(sys.argv[2],))`,env.BARE_DB,previewId]);
    await setImagePreviews(true);
    await owner.goto(resourceRoom);
    await imageCard.locator('[data-image-state=ready]').waitFor(timeout);
    assert.equal(await imageLink.locator('img').getAttribute('width'),null);
    const legacyFrame=await imageLink.boundingBox();
    assert.deepEqual([legacyFrame.width,legacyFrame.height],[readyFrame.width,readyFrame.height]);
    const history=await json(owner,endpoint+'/channel',{name:'history-browser'});
    await json(member,`/w/${ws}/c/${history.id}/details/join`,{});
    const fixture=await owner.evaluate(async ([ws,channel])=>{
        const token=document.querySelector('meta[name=csrf-token]').content;
        const url=`/w/${ws}/c/${channel}/messages/send`;
        const sent=[];
        for (let i=0;i<100;i++) {
            const response=await fetch(url,{method:'POST',headers:{'X-CSRF-Token':token,'Content-Type':'application/json'},
                body:JSON.stringify({body:`History browser fixture ${i}`})});
            sent.push((await response.json()).id);
        }
        return sent;
    },[ws,history.id]);
    const historyUrl=base+`/app/${workspaceKey}/channel/${history.id}-history-browser`;
    const delayedLoads=[];
    let openHistory;
    const pendingHistory=new Promise(resolve=>openHistory=resolve);
    await member.route(/\/c\/\d+\/(timeline|details\/details)\?/,async route=>{
        if (!new URL(route.request().url()).pathname.includes('/c/'+history.id+'/')) return route.continue();
        delayedLoads.push(route.request().url());
        await pendingHistory;
        await route.continue();
    });
    await member.goto(historyUrl);
    await member.locator('.timeline-loading').getByRole('status').waitFor(timeout);
    await member.locator('.resource-skeleton').waitFor(timeout);
    openHistory();
    await member.locator('#timeline').getByText('History browser fixture 99',{exact:true}).waitFor(timeout);
    assert.ok(delayedLoads.length>=2);
    await member.unroute(/\/c\/\d+\/(timeline|details\/details)\?/);
    await member.locator('#timeline-latest').waitFor({state:'hidden',...timeout});
    await member.locator(`#sidebar-groups a[data-channel="${history.id}"][aria-current="page"]`).click();
    assert.ok(await member.locator('#chat-scroll').evaluate(node=>node.scrollHeight-node.clientHeight-node.scrollTop<2));
    await member.locator('#chat-scroll').evaluate(node=>node.scrollTop-=250);
    await member.reload();
    const newest=member.locator(`#timeline [data-message="${fixture[99]}"]`);
    await newest.waitFor(timeout);
    const atNewest=()=>{const node=document.querySelector('#chat-scroll'); return node.scrollHeight-node.clientHeight-node.scrollTop<2;};
    await member.waitForFunction(atNewest,null,timeout);
    // Simulate an attachment acquiring its intrinsic height after the timeline is shown.
    await newest.evaluate(node=>node.style.minHeight='900px');
    await member.waitForFunction(atNewest,null,timeout);
    const readingPosition=await member.locator('#chat-scroll').evaluate(node=>node.scrollTop-=250);
    await newest.evaluate(node=>node.style.minHeight='1000px');
    await member.evaluate(()=>new Promise(resolve=>requestAnimationFrame(()=>requestAnimationFrame(resolve))));
    assert.equal(await member.locator('#chat-scroll').evaluate(node=>node.scrollTop),readingPosition);
    await member.goto(historyUrl+`?t=${fixture[12]}`);
    await member.locator(`#thread-timeline [data-message="${fixture[12]}"]`).waitFor(timeout);
    await newest.waitFor(timeout);
    await member.locator('#timeline-latest').waitFor({state:'hidden',...timeout});
    await member.waitForFunction(atNewest,null,timeout);
    await member.goto(base+`/app/${workspaceKey}/channel/${shared}-resource-room`);
    await owner.goto(historyUrl+`?m=${fixture[50]}`);
    const focus=owner.locator(`#timeline [data-message="${fixture[50]}"]`);
    await focus.waitFor(timeout);
    assert.ok(await focus.evaluate(el=>el.classList.contains('highlight')));
    for (const index of [49,51])
        await owner.locator('#timeline').getByText(`History browser fixture ${index}`,{exact:true}).waitFor(timeout);
    await owner.locator('#chat-scroll').evaluate(el=>el.scrollTop=0);
    await owner.locator('#timeline').getByText('History browser fixture 0',{exact:true}).waitFor(timeout);
    await owner.locator('#chat-scroll').evaluate(el=>el.scrollTop=el.scrollHeight);
    await owner.locator('#timeline').getByText('History browser fixture 99',{exact:true}).waitFor(timeout);
    await owner.locator('#timeline-latest').click();
    await owner.locator('#timeline-latest').waitFor({state:'hidden',...timeout});
    await owner.locator('#timeline [data-day]').first().click();
    const jump=owner.getByRole('dialog',{name:'Jump to date'});
    assert.equal(await jump.getByRole('button',{name:/^Last /}).count(),6);
    const dateRequest=owner.waitForRequest(req=>new URL(req.url()).searchParams.has('day'),timeout);
    await jump.getByRole('button',{name:'Yesterday',exact:true}).click();
    const requested=new Date(Number(new URL((await dateRequest).url()).searchParams.get('day'))*1000);
    const today=new Date();
    assert.equal(requested.toDateString(),new Date(today.getFullYear(),today.getMonth(),today.getDate()-1).toDateString());
    await jump.waitFor({state:'hidden',...timeout});
    await owner.locator('#timeline [data-day]').first().click();
    await jump.getByRole('button',{name:'Jump',exact:true}).click();
    await jump.waitFor({state:'hidden',...timeout});
    await owner.locator(`#timeline [data-message="${fixture[0]}"]`).waitFor(timeout);
    const historyApi=`/w/${ws}/c/${history.id}`;
    let continueLatest, continueSend;
    const latestRequested=new Promise(resolve=>{ continueLatest=resolve; });
    const sendRequested=new Promise(resolve=>{ continueSend=resolve; });
    await owner.route(url=>url.pathname===historyApi+'/timeline'&&url.search==='?data=1',async route=>{
        await latestRequested;
        await route.continue();
    },{times:1});
    await owner.route(url=>url.pathname===historyApi+'/messages/send',async route=>{
        await sendRequested;
        await route.continue();
    },{times:1});
    await post(owner,'Send immediately from older history');
    const optimistic=owner.locator('#timeline .message-page:last-child [data-pending-message]');
    await optimistic.getByText('Sending…').waitFor(timeout);
    assert.ok(await optimistic.evaluate(node=>node.getBoundingClientRect().bottom<=document.querySelector('#chat-scroll').getBoundingClientRect().bottom+1));
    continueLatest();
    continueSend();
    await message(owner,'Send immediately from older history');
    const toggleDetails=member.getByRole('button',{name:'Toggle channel details'});
    if (await toggleDetails.getAttribute('aria-expanded')==='false') await toggleDetails.click();
    await member.getByRole('button',{name:'Leave channel',exact:true}).click();
    await member.getByRole('dialog',{name:'Leave channel'}).getByRole('button',{name:'Leave channel'}).click();
    await member.locator(`#sidebar-groups [data-channel="${shared}"]`).waitFor({state:'detached',...timeout});

    await owner.goto(base+workspaceHome+'/settings/data');
    const editWindow=owner.getByLabel('Time allowed to edit a message (minutes)');
    assert.equal(await editWindow.inputValue(),'120');
    await editWindow.fill('45');
    await openRole(owner,'Save edit window').click();
    await owner.getByText('Message edit window saved.',{exact:true}).waitFor(timeout);
    await owner.reload();
    assert.equal(await editWindow.inputValue(),'45');

    const moderated=(await json(owner,endpoint+'/channel',{name:'browser-moderation'})).id;
    const moderatedApi=`/w/${ws}/c/${moderated}`;
    await json(member,moderatedApi+'/details/join',{});
    const moderatedUrl=base+workspaceHome+`/channel/${moderated}-browser-moderation`;
    await Promise.all([owner.goto(moderatedUrl),member.goto(moderatedUrl)]);
    const moderatedRoot=await json(owner,moderatedApi+'/messages/send',{body:'Moderate this thread'});
    const rootSelector=`#timeline [data-message="${moderatedRoot.id}"]`;
    const ownerRoot=owner.locator(rootSelector), memberRoot=member.locator(rootSelector);
    await memberRoot.hover();
    await memberRoot.getByRole('button',{name:'More message actions'}).click();
    assert.equal(await memberRoot.getByRole('button',{name:'Lock thread',exact:true}).count(),0);
    await member.keyboard.press('Escape');
    await memberRoot.getByRole('button',{name:'Reply in thread',exact:true}).click();
    await member.locator('#thread-form').waitFor(timeout);
    await ownerRoot.hover();
    await ownerRoot.getByRole('button',{name:'More message actions'}).click();
    await ownerRoot.getByRole('button',{name:'Lock thread',exact:true}).click();
    await member.getByText('This thread is locked.',{exact:true}).waitFor(timeout);
    assert.equal(await member.locator('#thread-form').isVisible(),false);
    await ownerRoot.hover();
    await ownerRoot.getByRole('button',{name:'More message actions'}).click();
    await ownerRoot.getByRole('button',{name:'Unlock thread',exact:true}).click();
    await member.locator('#thread-form').waitFor(timeout);
    const moderationDetails=owner.getByRole('button',{name:'Toggle channel details'});
    if (await moderationDetails.getAttribute('aria-expanded')==='false') await moderationDetails.click();
    await owner.getByRole('button',{name:'Edit channel',exact:true}).click();
    await owner.getByLabel('Channel name').fill('browser-announcements');
    await owner.getByLabel('Description').fill('Announcements for the workspace');
    await owner.getByLabel('Who can post').selectOption('selected');
    await openRole(owner,'Save changes').click();
    await member.getByText('Posting is restricted in this channel.',{exact:true}).first().waitFor(timeout);
    assert.equal(await headerCall(member,'Start audio call').count(),0);
    assert.equal(await headerCall(member,'Start video call').count(),0);
    assert.equal(await headerCall(member,'Call options').count(),0);
    await member.locator('#timeline').getByText('Renamed #browser-moderation to #browser-announcements.',{exact:true}).waitFor(timeout);
    await member.locator('#timeline').getByText('Changed the channel description to “Announcements for the workspace”.',{exact:true}).waitFor(timeout);
    await owner.getByRole('button',{name:'Manage members',exact:true}).click();
    await owner.getByRole('checkbox',{name:'Allow Member alias to post',exact:true}).check();
    await member.locator('#thread-form').waitFor(timeout);

    const secondWorkspace=(await json(owner,endpoint+'/workspace',{name:'Notification Lab'})).id;
    const secondPath=`/w/${secondWorkspace}`;
    const newScope=await json(owner,secondPath+'/state');
    assert.equal(newScope.message_edit_minutes,120);
    const secondGeneral=newScope.channels.find(row=>row.name==='general').id;
    const bot=await json(owner,secondPath+'/bots',{action:'create',name:'Notification Fixture'});
    await json(owner,secondPath+'/bots',{action:'grant',id:bot.id,channel:secondGeneral});
    await owner.goto(base+workspaceHome+`/channel/${channel}-general`);
    await json(owner,'/activity',{id:0});
    const rail=owner.locator('#rail-workspace');
    const dot=rail.locator('[data-other-workspace-unread]');
    await rail.locator('.workspace-icon').waitFor(timeout);
    assert.equal(await dot.isVisible(),false);
    const signal=await owner.request.post(base+`/api/v1/workspaces/${secondWorkspace}/channels/${secondGeneral}/messages`,{
        headers:{
            Authorization:'Bearer '+bot.token, Origin:base,
            'X-CSRF-Token':await owner.locator('meta[name="csrf-token"]').getAttribute('content'),
        },
        data:{text:'@Browser Owner check workspace badges'},
    });
    assert.equal(signal.status(),201,await signal.text());
    await dot.waitFor(timeout);
    await rail.click();
    const otherWorkspace=owner.locator(`#workspace-menu [data-switch="${secondWorkspace}"]`);
    assert.equal(await otherWorkspace.locator('[data-workspace-unread]').textContent(),'1');
    await otherWorkspace.click();
    await owner.waitForURL(url=>url.pathname.startsWith(`/app/${newScope.workspaces.find(row=>row.id===secondWorkspace).url_key}/`));
    await dot.waitFor({state:'hidden',...timeout});
    assert.deepEqual(errors,[]);
    console.log('Browser workflows passed');
} catch(error) {
    if (process.env.CHAT_SCREENSHOTS) {
        const label=process.env.SSC_TEST_CALLS_ONLY === '1' ? 'chat-calls' : 'chat';
        for (const [index,context] of contexts.entries()) {
            for (const page of context.pages()) await page.screenshot({path:`build/${label}-failure-${index}.png`}).catch(()=>{});
        }
        writeFileSync('build/browser-server.log',serverLog);
        if (callServer) writeFileSync('build/browser-videocalls.log',callServerLog);
    }
    throw error;
} finally {
    await browser.close();
    server.kill('SIGTERM');
    await once(server,'exit');
    if (controlProxy) {
        controlProxy.closeAllConnections();
        controlProxy.close();
    }
    if (callServer) {
        callServer.kill('SIGTERM');
        await once(callServer,'exit');
    }
    rmSync(temp,{recursive:true,force:true});
}
