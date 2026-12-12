if not CLIENT then return end
local active = "glua_studio/active_v2.txt"
local root, key
local name = "GLuaStudio.Client.v2"
local peer = tostring(os.time()) .. "_" .. string.format("%.0f",SysTime()*1000000)
local tick = 0
local nextProbe = 0
local last = ""
local function write(fileName,value)
    file.Write(root .. fileName .. ".txt", value)
end
local function read(fileName)
    return file.Read(root .. fileName .. ".txt","DATA")
end
local function reply(id,status,text)
    local body = id .. "\n" .. status .. "\n" .. (text or ""):sub(1,65536)
    write("result",body)
    write("done",id)
end
local function process(id)
    local body = read("request")
    if not body or #body > 1050000 then return end
    local serial,action,title,code = body:match("^(%d+)\n(%a+)\n([^\n]+)\n(.*)$")
    if serial ~= id or (action ~= "check" and action ~= "run") then return end
    last = id
    local fn = CompileString(code,"@" .. title,false)
    if type(fn) ~= "function" then return reply(id,"syntax",tostring(fn)) end
    if action == "check" then return reply(id,"valid") end
    local log,size = {},0
    local function output(...)
        print(...)
        if size >= 60000 then return end
        local parts = {}
        for i = 1, select("#",...) do
            parts[i] = tostring(select(i,...))
        end
        local line = table.concat(parts,"\t"):sub(1,60000-size)
        size = size + #line + 1
        log[#log+1] = line
    end
    setfenv(fn,setmetatable({print=output},{__index=_G,__newindex=_G}))
    local ok,result = xpcall(fn,debug.traceback)
    if result ~= nil then log[#log+1] = tostring(result) end
    reply(id,ok and "ok" or "error",table.concat(log,"\n"))
end
timer.Create(name,0.12,0,function()
    local now = SysTime()
    if now >= nextProbe then
        nextProbe = now + 0.8
        local current = file.Exists(active,"DATA") and file.Read(active,"DATA")
        if not current or #current ~= 32 or not current:match("^[0-9a-f]+$") then
            key,root = nil,nil
            return
        end
        if key ~= current then
            key = current
            root = "glua_studio/" .. key .. "/"
            last = ""
            tick = 0
        end
        local lease = tonumber(read("lease") or "")
        if not lease or math.abs(os.time()-lease) > 8 then
            root = nil
            key = nil
            return
        end
        tick = tick + 1
        write("heartbeat",peer .. ":" .. tick)
    end
    if not root or not file.Exists(root .. "ready.txt","DATA") then return end
    local ready = read("ready")
    if not ready then return end
    local target,id = ready:match("^([%d_]+):(%d+)$")
    if target ~= peer or id == last then return end
    if file.Read(active,"DATA") ~= key then return end
    local lease = tonumber(read("lease") or "")
    if not lease or math.abs(os.time()-lease) > 8 then return end
    local ok,err = xpcall(function() process(id) end,debug.traceback)
    if not ok then
        last = id
        reply(id,"error",tostring(err))
    end
end)
