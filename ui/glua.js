CodeMirror.defineMode("glua", () => {
    const keys = new Set("and break continue do else elseif end false for function goto if in local nil not or repeat return then true until while".split(" "))
    const known = new Set("CLIENT SERVER LocalPlayer IsValid Vector Angle Color Entity CurTime RealTime FrameTime pairs ipairs print tostring tonumber type Msg MsgN ErrorNoHalt".split(" "))
    function block(s,state) {
        const pos=s.string.indexOf(state.end,s.pos)
        if(pos<0) s.skipToEnd()
        else {s.pos=pos+state.end.length; state.end=null}
        return state.style
    }
    function quoted(s,state) {
        let c,slash=false
        while((c=s.next())!=null) {
            if(c===state.quote&&!slash) {state.quote=null;break}
            slash=c==="\\"&&!slash
        }
        if(!slash) state.quote=null
        return "string"
    }
    return {
        startState:()=>({end:null,quote:null}),
        token(s,state) {
            if(state.end) return block(s,state)
            if(state.quote) return quoted(s,state)
            if(s.eatSpace()) return null
            let open=s.match(/^(--)?\[(=*)\[/)
            if(open||s.match("/*")) {
                state.style=!open||open[1]?"comment":"string"
                state.end=open?"]"+open[2]+"]":"*/"
                return block(s,state)
            }
            if(s.match("--")||s.match("//")) {s.skipToEnd();return "comment"}
            if(s.eat(/['"]/)) {state.quote=s.current();return quoted(s,state)}
            if(s.match(/^(?:0x[\da-f]+|\d+\.?\d*(?:e[-+]?\d+)?|\.\d+)/i)) return "number"
            if(s.match(/^[a-zA-Z_]\w*/)) {
                if(keys.has(s.current())) return "keyword"
                if(known.has(s.current())||s.match(/^\s*\(/,false)) return "builtin"
                return "variable"
            }
            if(s.match(/^(?:&&|\|\||!=|!|~=|==|<=|>=|[-+*/%<>=#^])/)) return "operator"
            s.next()
            return null
        }
    }
})
