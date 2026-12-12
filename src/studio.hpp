#pragma once
#include <windows.h>
#include <tlhelp32.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>
#include "syntax.hpp"
#include "dump.hpp"
#include "session.hpp"

namespace fs = std::filesystem;
using std::wstring;
using std::string;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
using Handle = std::unique_ptr<void,decltype(&CloseHandle)>;

inline string utf8(const wstring& s) {
    if (s.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,s.data(),int(s.size()),nullptr,0,nullptr,nullptr);
    if (!n) throw std::runtime_error("UTF-16");
    string out(n,0);
    WideCharToMultiByte(CP_UTF8,0,s.data(),int(s.size()),out.data(),n,nullptr,nullptr);
    return out;
}

inline wstring wide(const string& s, bool strict = false) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8,strict ? MB_ERR_INVALID_CHARS : 0,s.data(),int(s.size()),nullptr,0);
    if (!n || (strict && s.find('\0') != string::npos)) throw std::runtime_error("UTF-8");
    wstring out(n,0);
    MultiByteToWideChar(CP_UTF8,0,s.data(),int(s.size()),out.data(),n);
    std::replace(out.begin(),out.end(),L'\0',L'�');
    return out;
}

inline std::optional<string> readFile(const fs::path& path, size_t maxBytes = 1048576) {
    std::ifstream in(path,std::ios::binary|std::ios::ate);
    auto n = in.tellg();
    if (n < 0 || uint64_t(n) > maxBytes) return {};
    string data(size_t(n),0);
    if (!in.seekg(0) || !in.read(data.data(),n)) return {};
    return data;
}

inline wstring token() {
    GUID g{};
    if (FAILED(CoCreateGuid(&g))) throw std::runtime_error("GUID");
    wchar_t text[40]{};
    StringFromGUID2(g,text,40);
    wstring s(text+1,36);
    std::erase(s,L'-');
    CharLowerBuffW(s.data(),DWORD(s.size()));
    return s;
}

inline void saveFile(const fs::path& path,const string& data,bool replace=true) {
    auto tmp = path.parent_path() / (token()+L".tmp");
    std::ofstream out(tmp,std::ios::binary);
    out.write(data.data(),data.size());
    out.close();
    if (!out || !MoveFileExW(tmp.c_str(),path.c_str(),replace ? MOVEFILE_REPLACE_EXISTING : 0)) {
        DeleteFileW(tmp.c_str());
        throw std::runtime_error("write");
    }
}

inline bool validName(const wstring& name) {
    if (name.size() < 5 || name.size() > 96 || name[0] == '.' || name[0] == ' ' ||
        _wcsicmp(name.c_str()+name.size()-4,L".lua") || name.find_first_of(L"\\/:*?\"<>|") != wstring::npos ||
        std::any_of(name.begin(),name.end(),[](wchar_t ch){return ch < 32;})) return false;
    auto stem = name.substr(0,name.find('.'));
    while (!stem.empty() && stem.back() == ' ') stem.pop_back();
    CharUpperBuffW(stem.data(),DWORD(stem.size()));
    if (stem == L"CON" || stem == L"AUX" || stem == L"NUL" || stem == L"PRN") return false;
    return !(stem.size() == 4 && (stem.starts_with(L"COM") || stem.starts_with(L"LPT")) && iswdigit(stem.back()));
}

inline Handle gameHandle(const fs::path& root) {
    Handle snap(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0),CloseHandle);
    if (snap.get() == INVALID_HANDLE_VALUE) { snap.release(); return {nullptr,CloseHandle}; }
    PROCESSENTRY32W pe{sizeof(pe)};
    std::vector<PROCESSENTRY32W> candidates;
    if (Process32FirstW(snap.get(),&pe)) do {
        if (!_wcsicmp(pe.szExeFile,L"gmod.exe") || !_wcsicmp(pe.szExeFile,L"gmod_win64.exe"))
            candidates.push_back(pe);
    } while (Process32NextW(snap.get(),&pe));
    DWORD desktop{};
    if (!ProcessIdToSessionId(GetCurrentProcessId(),&desktop)) return {nullptr,CloseHandle};
    Handle client{nullptr,CloseHandle};
    for (auto& entry:candidates) {
        pe=entry;
        DWORD sid{};
        if (!ProcessIdToSessionId(pe.th32ProcessID,&sid) || sid != desktop) continue;
        if (std::any_of(candidates.begin(),candidates.end(),[&](const auto& parent) {
            return parent.th32ProcessID==pe.th32ParentProcessID && !_wcsicmp(parent.szExeFile,pe.szExeFile);
        })) continue;
        Handle proc(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,pe.th32ProcessID),CloseHandle);
        wchar_t path[32768];
        DWORD n = DWORD(std::size(path));
        std::error_code ec;
        if (!proc || !QueryFullProcessImageNameW(proc.get(),0,path,&n) || !fs::equivalent(path,root/pe.szExeFile,ec)) continue;
        if (WaitForSingleObject(proc.get(),0)!=WAIT_TIMEOUT) continue;
        if (client) return {nullptr,CloseHandle};
        client=std::move(proc);
    }
    return client;
}

struct Studio {
    using Sender = std::function<void(const wstring&,const wstring&,const wstring&)>;
    fs::path base, scripts, root, session;
    Sender post;
    Handle game{nullptr,CloseHandle};
    wstring heartbeat, request, pending, lastRun;
    Clock::time_point lease{}, seen{}, scan{}, sent{};
    fs::file_time_type newest = fs::file_time_type::clock::now();
    uint64_t serial = 0;
    bool connected = false, autoConnect = true;
    Handle owner{nullptr,CloseHandle};
    string peer;
    wstring state;
    fs::path activeFile() const { return root/"garrysmod"/"data"/"glua_studio"/"active_v2.txt"; }
    fs::path clientFile() const { return root/"garrysmod"/"lua"/"autorun"/"client"/"glua_studio.lua"; }

    void status(const wstring& value,const wstring& text) {
        if (value==state && value!=L"off") return;
        state=value;
        post(L"state",value,text);
    }

    void pause(const wstring& reason) {
        autoConnect=false;
        stop(reason);
    }

    Studio(fs::path dir,Sender sender) : base(dir), scripts(dir/"scripts"), post(sender) {
        fs::create_directories(scripts);
        if (!fs::exists(base/"initialized")) {
            for (auto& f:fs::directory_iterator(base/"samples"))
                fs::copy_file(f.path(),scripts/f.path().filename(),fs::copy_options::skip_existing);
            saveFile(base/"initialized","1");
        }
        auto cfg = readFile(base/"game.txt",32768);
        root = cfg ? fs::path(wide(*cfg,true)) : fs::path(LR"(C:\Program Files (x86)\Steam\steamapps\common\GarrysMod)");
    }

    void list() {
        std::vector<wstring> names;
        for (auto& f:fs::directory_iterator(scripts)) {
            auto name = f.path().filename().wstring();
            if (f.is_regular_file() && validName(name)) names.push_back(name);
        }
        std::sort(names.begin(),names.end(),[](const auto& a, const auto& b){
            if (a == b) return false;
            if (a == L"welcome.lua" || b == L"welcome.lua") return a == L"welcome.lua";
            if (a == L"utilities.lua" || b == L"utilities.lua") return a == L"utilities.lua";
            return a < b;
        });
        wstring all;
        for (auto& name:names) all += name + L"\n";
        post(L"files",L"",all);
    }

    void stop(const wstring& why) {
        if (!session.empty()) {
            if (owner && readFile(activeFile(),64) == session.filename().string()) {
                std::error_code ignore;
                fs::remove(activeFile(),ignore);
            }
            for (auto file : {"lease","ready","request","heartbeat","done","result"}) {
                std::error_code ec;
                fs::remove(session/(string(file)+".txt"),ec);
            }
            std::error_code ec;
            fs::remove(session,ec);
            session.clear();
        }
        owner.reset();
        connected = false;
        peer.clear();
        heartbeat.clear();
        if (pending == L"run") post(L"error",request,L"Сессия закрылась до ответа. Результат неизвестен.");
        pending.clear();
        status(autoConnect?L"search":L"off",why);
    }

    void beginSession(Clock::time_point now) {
        if (!autoConnect || !session.empty()) return;
        if (!game) { status(L"search",L"Поиск Garry’s Mod…"); return; }
        auto installed=readFile(clientFile(),65536);
        if (!installed) {
            status(L"missing",L"Клиентский файл не найден в выбранной папке игры.");
            return;
        }
        std::erase(*installed,'\r');
        string expected=sessionSource;
        std::erase(expected,'\r');
        if (*installed!=expected) {
            status(L"conflict",L"В папке игры другая версия glua_studio.lua. Файл оставлен без изменений.");
            return;
        }
        Handle lock(CreateMutexW(nullptr,FALSE,L"Local\\GLuaStudio.Client.v2"),CloseHandle);
        if (!lock || GetLastError()==ERROR_ALREADY_EXISTS) {
            status(L"busy",L"Сеанс уже открыт в другом окне редактора.");
            return;
        }
        owner=std::move(lock);
        auto key=token();
        auto dir=activeFile().parent_path()/key;
        if (!fs::create_directories(dir)) throw std::runtime_error("session");
        session=dir;
        seen=lease=now;
        saveFile(dir/"lease.txt",std::to_string(std::time(nullptr)));
        saveFile(activeFile(),utf8(key));
        status(L"wait",std::format(L"Garry’s Mod найден · PID {}. Жду ответа клиентской Lua.",GetProcessId(game.get())));
    }

    void start() {
        if (!session.empty()) { pause(L"Автоподключение приостановлено.");return; }
        autoConnect=true;
        scan={};
        poll();
    }

    void install() {
        if (!fs::is_directory(clientFile().parent_path()) ||
            (!fs::is_regular_file(root/"gmod.exe") && !fs::is_regular_file(root/"gmod_win64.exe"))) {
            post(L"warn",L"",L"Проверь путь к Garry’s Mod в настройках.");
            return;
        }
        if (fs::exists(clientFile())) {
            post(L"warn",L"",L"glua_studio.lua уже существует. Файл не изменён.");
            return;
        }
        saveFile(clientFile(),sessionSource,false);
        post(L"installed",L"",L"Клиентский файл установлен. Загрузи карту.");
        autoConnect=true;
        scan={};
    }

    void submit(const wstring& action,const wstring& id,const wstring& title,const wstring& code) {
        if (!validName(title)) { post(L"error",id,L"Недопустимое имя файла."); return; }
        auto data = utf8(code);
        if (data.size()>1048576) { post(L"error",id,L"Максимальный размер — 1 МиБ."); return; }
        if (action == L"check" && (!connected || pending == L"run")) {
            post(L"local",id,wide(syntaxCheck(data)));
            return;
        }
        if (!connected || !game || WaitForSingleObject(game.get(),0) != WAIT_TIMEOUT || Clock::now()-seen > 5s) {
            post(L"error",id,L"Нет ответа от клиентской Lua. Запуск не отправлен."); return;
        }
        if (pending == L"run") { post(L"error",id,L"Дождись результата предыдущего запуска."); return; }
        auto num = std::to_string(++serial);
        saveFile(session/"request.txt",num+"\n"+utf8(action)+"\n"+utf8(title)+"\n"+data);
        saveFile(session/"ready.txt",peer+":"+num);
        pending = action;
        request = id;
        sent = Clock::now();
        if (action == L"run") { lastRun = title; lastPid = GetProcessId(game.get()); post(L"sent",id,title); }
    }

    void dumps(bool manual) {
        fs::path found;
        auto stamp = manual ? fs::file_time_type::min() : newest;
        std::error_code ec;
        for (auto& f:fs::directory_iterator(root/"crashes",ec)) {
            auto ext = f.path().extension();
            if (ext != L".mdmp" && ext != L".dmp") continue;
            auto time = f.last_write_time(ec);
            if (!ec && time>stamp) { stamp=time; found=f.path(); }
        }
        if (found.empty()) { if (manual) post(L"warn",L"",L"В папке crashes нет дампов."); return; }
        if (!manual && fs::file_time_type::clock::now()-stamp < 1500ms) return;
        auto bytes = readFile(found,134217728);
        auto info = bytes ? analyzeDump(*bytes) : DumpInfo{};
        if (!manual) newest=stamp;
        wstring detail = info.details.empty() ? L"Нет данных об исключении, файл повреждён или больше 128 МиБ." : info.details;
        if (info.pid) detail += L" · PID "+std::to_wstring(info.pid);
        if (!manual && !lastRun.empty() && info.pid && info.pid==lastPid)
            detail += L"\nПоследний запуск: "+lastRun+L". Связь со сбоем не установлена.";
        post(L"dump",found.filename().wstring(),detail);
    }

    DWORD lastPid = 0;
    void poll() {
        auto now = Clock::now();
        if (now-scan > 1500ms) {
            scan = now;
            dumps(false);
            if (!game) game = gameHandle(root);
            if (game && lastPid != GetProcessId(game.get())) { lastRun.clear(); lastPid=GetProcessId(game.get()); }
            if (!game || WaitForSingleObject(game.get(),0)==WAIT_TIMEOUT) beginSession(now);
        }
        if (game && WaitForSingleObject(game.get(),0) == WAIT_OBJECT_0) {
            DWORD rc{};
            GetExitCodeProcess(game.get(),&rc);
            game.reset();
            stop(std::format(L"Игра завершилась с кодом 0x{:08X}.",rc));
            if (rc) post(L"exit",L"",std::format(L"Код выхода 0x{:08X}. Без дампа причина неизвестна.",rc));
            return;
        }
        if (session.empty()) return;
        if (now-lease>2s) {
            if (readFile(activeFile(),64)!=session.filename().string()) {
                pause(L"Файл подключения изменён. Сеанс остановлен.");
                return;
            }
            saveFile(session/"lease.txt",std::to_string(std::time(nullptr)));
            lease=now;
        }
        auto pulse = readFile(session/"heartbeat.txt",80);
        if (pulse && !pulse->empty() && wide(*pulse)!=heartbeat) {
            auto split=pulse->find(':');
            if (split!=string::npos && split>2 && split+1<pulse->size() &&
                pulse->find_first_not_of("0123456789_")==split &&
                pulse->find_first_not_of("0123456789",split+1)==string::npos) {
                auto from=pulse->substr(0,split);
                if (connected && from!=peer) {
                    stop(L"Клиентская Lua перезапущена. Восстанавливаю связь.");
                    return;
                }
                peer=from;
                heartbeat=wide(*pulse);
                seen=now;
                if (!connected) {
                    connected=true;
                    status(L"on",std::format(L"Клиентская Lua подключена · PID {}.",GetProcessId(game.get())));
                }
            }
        }
        if (connected && now-seen>10s) {
            stop(L"Нет ответа от клиента. Восстанавливаю связь.");
            return;
        }
        if (pending.empty()) return;
        auto num = std::to_string(serial);
        if (readFile(session/"done.txt",32) == num) {
            auto data = readFile(session/"result.txt",66000);
            if (data && data->starts_with(num+"\n")) {
                auto i=data->find('\n',num.size()+1);
                if (i != string::npos) {
                    auto status=data->substr(num.size()+1,i-num.size()-1);
                    if (status=="ok" || status=="valid" || status=="error" || status=="syntax") {
                        post(wide(status),request,wide(data->substr(i+1)));
                        pending.clear();
                    }
                }
            }
        }
        if (!pending.empty() && now-sent>15s) stop(L"Время ожидания ответа истекло.");
    }

    void command(wstring op,wstring key,wstring body) {
        if (op==L"init") { post(L"path",L"",root.wstring()); list(); }
        else if (op==L"list") list();
        else if (op==L"connect") start();
        else if (op==L"pause") pause(L"Автоподключение приостановлено.");
        else if (op==L"install") install();
        else if (op==L"dump") dumps(true);
        else if (op==L"root") {
            fs::path dir(body);
            if (!dir.is_absolute() || !fs::is_directory(dir/"garrysmod") ||
                (!fs::is_regular_file(dir/"gmod.exe") && !fs::is_regular_file(dir/"gmod_win64.exe"))) {
                post(L"warn",L"",L"Выбери папку GarrysMod с gmod.exe или gmod_win64.exe."); return;
            }
            stop(L"Путь к игре изменён.");
            game.reset();
            saveFile(base/"game.txt",utf8(body));
            root=dir;
            scan={};
            autoConnect=true;
            post(L"path",L"",body);
        } else if (op==L"run" || op==L"check") {
            auto i = body.find('\n');
            if (i!=wstring::npos) submit(op,key,body.substr(0,i),body.substr(i+1));
        } else if (op==L"open" || op==L"create" || op==L"save") {
            auto file = scripts/key;
            if (!validName(key)) { post(L"warn",L"",L"Укажи корректное имя с расширением .lua."); return; }
            if (op==L"open") {
                auto data = readFile(file);
                if (!data) { post(L"warn",L"",L"Файл недоступен или больше 1 МиБ."); return; }
                if (data->starts_with("\xef\xbb\xbf")) data->erase(0,3);
                post(L"opened",key,wide(*data,true));
            } else {
                auto bytes = utf8(body);
                if (bytes.size()>1048576) {post(L"warn",L"",L"Файл больше 1 МиБ.");return;}
                if (op==L"create" && fs::exists(file)) {post(L"warn",L"",L"Такой файл уже есть.");return;}
                saveFile(file,bytes,op==L"save");
                post(op==L"save"?L"saved":L"opened",key,body);
                list();
            }
        }
    }
};
