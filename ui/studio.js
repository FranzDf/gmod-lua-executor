"use strict"
const $=id=>document.getElementById(id)
const all=sel=>[...document.querySelectorAll(sel)]
const bridge=window.chrome.webview
const post=(op,key="",body="")=>bridge.postMessage([op,key,body].join("\n"))
const make=(tag,text="",cls="")=>{
    const el=document.createElement(tag)
    el.textContent=text
    el.className=cls
    return el
}
const icon=name=>{
    const i=make("i")
    i.setAttribute("data-lucide",name)
    return i
}
const renderIcons=()=>lucide.createIcons()
const clock=()=>new Date().toLocaleTimeString("ru-RU",{hour12:false})
const docs=new Map(),jobs=new Map()
let selected="",names=[],state="off",seq=0,lintTimer,historyList=[],first=true,runID=""
try {historyList=JSON.parse(localStorage.historyList||"[]")} catch {}
const cm=CodeMirror($("code"),{
    mode:"glua",lineNumbers:true,indentUnit:4,tabSize:4,indentWithTabs:false,
    extraKeys:{Tab:c=>c.somethingSelected()?c.indentSelection("add"):c.replaceSelection("    "),"Shift-Tab":c=>c.indentSelection("subtract")}
})
function log(level,message) {
    const row=make("div","",level)
    row.append(make("time",clock()),make("em","["+level+"]"),make("span",message))
    const out=$("log")
    out.append(row)
    while(out.children.length>400) out.firstChild.remove()
    out.scrollTop=out.scrollHeight
}
const modal=$("dialog")
let accept=null
function ask(title,note,action,ok="ОК",input="",detail="") {
    modal.querySelector("h2").textContent=title
    modal.querySelector("p").textContent=note
    $("filename").hidden=!input
    $("filename").value=input
    modal.querySelector("pre").hidden=!detail
    modal.querySelector("pre").textContent=detail
    $("cancel").hidden=!action
    $("confirm").textContent=ok
    accept=action
    if(!modal.open) modal.showModal()
    if(input) { $("filename").focus();$("filename").setSelectionRange(0,input.length-4) }
    else $("confirm").focus()
}
$("cancel").onclick=()=>modal.close()
$("confirm").onclick=()=>{modal.close();if(accept)accept($("filename").value.trim())}
$("filename").onkeydown=e=>{if(e.key==="Enter")$("confirm").click()}
function warn(msg) {log("error",msg);ask("GLua Studio",msg)}
const pages={
    editor:["Редактор","Пишите и запускайте Lua-скрипты"],
    library:["Мои скрипты","Файлы проекта"],
    history:["История","Запуски скриптов и отчёты о сбоях"],
    settings:["Настройки","Редактор и подключение к игре"]
}
function page(id) {
    all(".page").forEach(el=>el.hidden=el.id!==id)
    all("nav button").forEach(el=>el.classList.toggle("active",el.dataset.page===id))
    document.querySelector("h1").textContent=pages[id][0]
    $("desc").textContent=pages[id][1]
    if(id==="editor") cm.refresh()
    if(id==="library") post("list")
    if(id==="history") showHistory()
}
all("nav button").forEach(el=>el.onclick=()=>page(el.dataset.page))
function addFile(text="") {
    let n=1
    while(names.includes("script"+n+".lua")) n++
    ask("Новый скрипт","Имя файла",s=>{if(s)post("create",/\.lua$/i.test(s)?s:s+".lua",text)},"Создать","script"+n+".lua")
}
all(".add").forEach(el=>el.onclick=()=>addFile())
$("project").onclick=()=>{
    $("files").hidden=!$("files").hidden
    $("project").firstElementChild.style.transform=$("files").hidden?"rotate(-90deg)":""
}
function openFile(name) {
    if(docs.has(name)) select(name)
    else post("open",name)
}
function renderFiles() {
    for(const id of ["files","cards"]) {
        const container=$(id)
        container.replaceChildren()
        for(const name of names) {
            const b=make("button","",selected===name?"selected":"")
            b.title=name
            b.append(icon("file"),make("span",name))
            b.onclick=()=>openFile(name)
            container.append(b)
        }
    }
    renderIcons()
}
function tabs() {
    const tabs=$("tabs")
    tabs.replaceChildren()
    docs.forEach((v,name)=>{
        const tab=make("div","","tab"+(name===selected?" current":""))
        const cross=make("button")
        cross.append(icon("x"))
        cross.title="Закрыть"
        cross.onclick=e=>{e.stopPropagation();closeFile(name)}
        tab.append(icon("file"),make("span",name+(v.dirty?" •":"")),cross)
        tab.title=name
        tab.onclick=()=>select(name)
        tabs.append(tab)
    })
    renderIcons()
    tabs.querySelector(".current")?.scrollIntoView({block:"nearest"})
}
function closeFile(name) {
    const remove=()=>{
        docs.delete(name)
        if(selected===name) select([...docs.keys()].at(-1)||"")
        else tabs()
    }
    if(docs.get(name).dirty) ask("Закрыть "+name+"?","Несохранённые изменения будут потеряны.",remove,"Закрыть без сохранения")
    else remove()
}
function select(name) {
    clearTimeout(lintTimer)
    diagnostic("")
    selected=name
    const v=docs.get(name)
    cm.swapDoc(v?v.doc:new CodeMirror.Doc("","glua"))
    cm.setOption("readOnly",!name)
    $("search").hidden=true
    page("editor")
    tabs()
    renderFiles()
    position()
    if(name) schedule()
}
function opened(name,text) {
    const doc=new CodeMirror.Doc(text,"glua")
    const v={doc,saved:doc.getValue(),dirty:false,version:0,guides:[]}
    docs.set(name,v)
    select(name)
    if(name==="welcome.lua" && doc.lineCount()>=12 && doc.getLine(3)==='local playerName = "Игрок"') {
        for(const [line,msg] of [[0,"Добро пожаловать в GLua Studio"],[1,"Здесь можно подготовить свой первый скрипт."],[11,"Нажмите «Выполнить», чтобы запустить скрипт."]]) {
            if(doc.getLine(line)==="") {
                const hint=make("span","-- "+msg,"guide")
                v.guides.push(doc.setBookmark({line,ch:0},{widget:hint}))
            }
        }
    }
}
function position() {
    const cur=cm.getCursor()
    $("pos").textContent="Стр "+(cur.line+1)+", стлб "+(cur.ch+1)
}
cm.on("cursorActivity",position)
let mark=null
function diagnostic(text) {
    if(mark!==null) cm.removeLineClass(mark,"background","errorLine")
    mark=null
    const banner=$("diagnostic")
    banner.hidden=!text
    banner.textContent=text
    banner.title=text
    if(text) {
        const m=text.match(/:(\d+):/)
        if(m) {
            const line=Math.max(0,Math.min(cm.lineCount()-1,Number(m[1])-1))
            mark=cm.addLineClass(line,"background","errorLine")
            banner.onclick=()=>{cm.setCursor(line,0);cm.focus()}
        } else banner.onclick=null
    }
    cm.refresh()
}
function schedule(){
    clearTimeout(lintTimer)
    if(selected && $("check").checked) lintTimer=setTimeout(()=>submit("check"),390)
}
cm.on("changes",()=>{
    const v=docs.get(selected)
    if(!v || v.doc!==cm.getDoc()) return
    v.guides.splice(0).forEach(item=>item.clear())
    v.version++
    const dirty=v.saved!==cm.getValue()
    if(dirty!==v.dirty) {v.dirty=dirty;tabs()}
    if(!$("diagnostic").hidden) diagnostic("")
    schedule()
})
function save() {
    if(!selected) return addFile()
    post("save",selected,cm.getValue())
}
function submit(action) {
    if(!selected) { if(action==="run")addFile();return }
    const v=docs.get(selected)
    if(action==="run" && state!=="on") {log("wait","Запуск не отправлен. Дождись подключения к карте.");if(state==="off"||state==="missing")connect();return}
    if(action==="run" && runID) {log("wait","Дождись завершения скрипта.");return}
    clearTimeout(lintTimer)
    for(const [id,j] of jobs) if(j.action==="check") jobs.delete(id)
    const id=String(++seq),text=v.doc.getValue()
    jobs.set(id,{action,name:selected,v,ver:v.version,text})
    if(action==="run") runID=id
    post(action,id,selected+"\n"+text)
}
$("run").onclick=$("quick").onclick=()=>submit("run")
$("clear").onclick=()=>$("log").replaceChildren()
function showHistory() {
    const box=$("entries")
    box.replaceChildren()
    if(!historyList.length) box.append(make("small","История пока пуста."))
    historyList.forEach(item=>{
        const row=make("button")
        row.append(icon(item.dump?"file-warning":"file-code"),make("b",item.name),make("small",item.status),make("small",item.time,"spacer"))
        row.onclick=()=>ask(item.name,item.time+" · "+item.status,item.dump?null:()=>addFile(item.text),item.dump?"Закрыть":"Открыть копию","",item.output||item.text)
        box.append(row)
    })
    renderIcons()
}
function record(item) {
    historyList.unshift({...item,time:new Date().toLocaleString("ru-RU")})
    historyList.length=Math.min(80,historyList.length)
    if($("persist").checked) {
        let s=JSON.stringify(historyList)
        while(s.length>1900000 && historyList.length>1) {historyList.pop();s=JSON.stringify(historyList)}
        try{localStorage.historyList=s}catch{log("wait","История доступна только до закрытия окна.")}
    }
    showHistory()
}
$("erase").onclick=()=>ask("Очистить историю?","Файлы проекта сохранятся.",()=>{historyList=[];localStorage.removeItem("historyList");showHistory()},"Очистить")
$("lastDump").onclick=()=>post("dump")
$("apply").onclick=()=>post("root","",$("gamepath").value.trim())
function prefs() {
    const size=Math.max(9,Math.min(24,Number($("size").value)||10))
    $("size").value=size
    document.documentElement.style.setProperty("--font",size+"px")
    cm.setOption("lineWrapping",$("wrap").checked)
    cm.refresh()
    if(!$("check").checked) diagnostic("")
    if(!$("persist").checked) localStorage.removeItem("historyList")
    schedule()
}
for(const id of ["size","wrap","check","persist"]) {
    const el=$(id),prop=id==="size"?"value":"checked"
    if(localStorage.getItem(id)!==null) el[prop]=JSON.parse(localStorage.getItem(id))
    el.onchange=()=>{localStorage.setItem(id,JSON.stringify(el[prop]));prefs()}
}
prefs()
function connect(){
    if(state==="missing") {
        ask("Установить клиентский файл?","Создать garrysmod/lua/autorun/client/glua_studio.lua в выбранной игре? Существующие файлы не заменяются.",()=>post("install"),"Установить")
        return
    }
    post(["wait","search","on","busy"].includes(state)?"pause":"connect")
}
all(".connect").forEach(el=>el.onclick=connect)
$("info").onclick=()=>ask("Автоподключение","Редактор ищет клиент Garry’s Mod и ждёт ответа от glua_studio.lua после загрузки карты. Если карта уже была открыта во время установки, загрузи её заново. Доступность локальных скриптов зависит от режима игры. После смены карты подключение восстановится автоматически. Скрипты запускаются только по кнопке или Ctrl+Enter.")
function session(key,text) {
    state=key
    const on=key==="on"
    const [label,hint,button,short]={
        off:["Отключено","Автоподключение на паузе.","Подключить","Пауза"],
        search:["Поиск игры","Запусти Garry’s Mod и загрузи карту.","Пауза","Поиск"],
        wait:["Игра найдена","Ждём ответа Lua. Если файл установлен на открытой карте, перезагрузи карту.","Пауза","Ждём Lua"],
        on:["Подключено","Клиент готов к запуску скриптов.","Отключить","Готов"],
        missing:["Нужна настройка","Клиентский файл отсутствует.","Установить","Нет файла"],
        busy:["Сеанс занят","Другое окно уже подключается к игре.","Пауза","Занято"],
        conflict:["Версии отличаются","Проверь glua_studio.lua в папке игры.","Проверить","Конфликт"]
    }[key]
    document.body.classList.toggle("online",on)
    all(".connect span").forEach(el=>el.textContent=button)
    document.querySelector(".status").textContent=$("footstate").textContent=label
    $("hint").textContent=hint
    $("state").textContent=short
    $("lang").textContent=$("env").textContent=on?"GLua":"Lua"
    if(text) log(on?"ok":"wait",text)
    if(!on) runID=""
    schedule()
}
function find(reverse) {
    const str=$("query").value
    if(!str)return
    let cur=cm.getSearchCursor(str,cm.getCursor(reverse?"from":"to"),true)
    if(!cur.find(reverse)){
        cur=cm.getSearchCursor(str,reverse?{line:cm.lastLine(),ch:cm.getLine(cm.lastLine()).length}:{line:0,ch:0},true)
        if(!cur.find(reverse)) {log("wait","Совпадений нет.");return}
    }
    cm.setSelection(cur.from(),cur.to())
    cm.scrollIntoView({from:cur.from(),to:cur.to()},30)
}
$("next").onclick=()=>find(false)
$("prev").onclick=()=>find(true)
$("hide").onclick=()=>{$("search").hidden=true;cm.focus()}
$("query").onkeydown=e=>{if(e.key==="Enter")find(e.shiftKey);if(e.key==="Escape")$("hide").click()}
function quit() {
    if([...docs.values()].some(v=>v.dirty)) ask("Выйти из GLua Studio?","Несохранённые изменения будут потеряны.",()=>post("quit"),"Выйти")
    else post("quit")
}
$("bar").onmousedown=e=>{if(e.button===0&&!e.target.closest("button"))post("drag")}
$("bar").ondblclick=e=>{if(!e.target.closest("button"))post("max")}
$("min").onclick=()=>post("min")
$("max").onclick=()=>post("max")
$("close").onclick=quit
document.addEventListener("keydown",e=>{
    if(modal.open||!e.ctrlKey||e.altKey) return
    const actions={KeyS:save,Enter:()=>submit("run"),KeyF:()=>{
        page("editor");$("search").hidden=false;$("query").focus();$("query").select()
    },KeyN:()=>addFile()}
    if(actions[e.code]){e.preventDefault();e.stopPropagation();actions[e.code]()}
},true)
bridge.addEventListener("message",e=>{
    const i=e.data.indexOf("\n"),j=e.data.indexOf("\n",i+1)
    const op=e.data.slice(0,i),key=e.data.slice(i+1,j),body=e.data.slice(j+1)
    if(op==="files") {
        names=body.split("\n").filter(Boolean)
        renderFiles()
        if(first){first=false;if(names.length)openFile(names[0]);else select("")}
    } else if(op==="opened") opened(key,body)
    else if(op==="saved"){
        const v=docs.get(key)
        if(v){v.saved=body;v.dirty=v.doc.getValue()!==body;tabs()}
        log("ok",key+" сохранён.")
    } else if(op==="state")session(key,body)
    else if(op==="installed") log("ok",body)
    else if(op==="warn"){runID="";warn(body)}
    else if(op==="path")$("gamepath").value=body
    else if(op==="closing")quit()
    else if(op==="exit"||op==="dump") {
        const name=key||"Игра завершилась"
        log("error",name+"\n"+body)
        record({name,dump:true,status:op==="exit"?"Выход":"Дамп",output:body})
        ask(name,body)
    } else if(op==="sent") log("info","Запуск "+body)
    else {
        const job=jobs.get(key)
        if(!job)return
        jobs.delete(key)
        const valid=op==="ok"||op==="valid"||op==="local"&&!body
        if(job.v===docs.get(selected)&&job.v.version===job.ver&&(job.action==="run"||$("check").checked))
            diagnostic(valid?"":(op==="local"?"Предварительно · ":"")+body)
        if(job.action==="run") {
            runID=""
            if(body) log(valid?"info":"error",body)
            if(valid)log("ok",job.name+" выполнен.")
            record({name:job.name,text:job.text,status:valid?"Выполнено":"Ошибка",output:body})
        }
    }
})
renderIcons()
log("info","GLua Studio готов к работе.")
log("wait","Ожидание подключения к Garry’s Mod.")
post("init")
