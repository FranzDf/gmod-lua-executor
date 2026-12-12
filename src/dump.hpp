#pragma once
#include <windows.h>
#include <dbghelp.h>
#include <string>
#include <string_view>
#include <format>
#include <filesystem>
#include <cstring>

struct DumpInfo {
    DWORD pid = 0;
    std::wstring details;
};

inline DumpInfo analyzeDump(std::string_view bytes) {
    auto read = [&]<class T>(uint64_t at, T& val) {
        if (at > bytes.size() || sizeof(T) > bytes.size()-at) return false;
        std::memcpy(&val,bytes.data()+at,sizeof(T));
        return true;
    };
    MINIDUMP_HEADER head{};
    if (!read(0,head) || head.Signature != MINIDUMP_SIGNATURE || head.NumberOfStreams > 4096) return {};
    MINIDUMP_EXCEPTION_STREAM fault{};
    MINIDUMP_MISC_INFO misc{};
    MINIDUMP_LOCATION_DESCRIPTOR modules{};
    bool good = false;
    for (uint64_t i=0;i<head.NumberOfStreams;++i) {
        MINIDUMP_DIRECTORY dir{};
        if (!read(head.StreamDirectoryRva+i*sizeof(dir),dir)) return {};
        auto loc = dir.Location;
        if (loc.Rva > bytes.size() || loc.DataSize > bytes.size()-loc.Rva) return {};
        if (dir.StreamType == ExceptionStream && loc.DataSize >= sizeof(fault))
            good = read(loc.Rva,fault);
        if (dir.StreamType == ModuleListStream) modules = loc;
        if (dir.StreamType == MiscInfoStream && loc.DataSize >= sizeof(misc)) read(loc.Rva,misc);
    }
    if (!good) return {};
    auto& ex = fault.ExceptionRecord;
    auto ip = ex.ExceptionAddress;
    std::wstring where = L"модуль не определён";
    ULONG count{};
    if (modules.DataSize >= 4 && read(modules.Rva,count) && count <= 16384 && count <= (modules.DataSize-4)/sizeof(MINIDUMP_MODULE)) {
        for (size_t i = 0; i < count; ++i) {
            MINIDUMP_MODULE mod{};
            if (!read(uint64_t(modules.Rva)+4+i*sizeof(mod),mod)) break;
            if (ip < mod.BaseOfImage || ip-mod.BaseOfImage >= mod.SizeOfImage) continue;
            ULONG len{};
            uint64_t n = mod.ModuleNameRva;
            if (!read(n,len) || !len || len%2 || len > 65534 || n+4+len > bytes.size()) break;
            std::wstring path(len/2,L' ');
            std::memcpy(path.data(),bytes.data()+n+4,len);
            where = std::format(L"{} + 0x{:X}",std::filesystem::path(path).filename().wstring(),ip-mod.BaseOfImage);
            break;
        }
    }
    std::wstring reason;
    switch (ex.ExceptionCode) {
        case EXCEPTION_ACCESS_VIOLATION:
            reason = L"Нарушение доступа к памяти";
            if (ex.NumberParameters >= 2) {
                auto op = ex.ExceptionInformation[0];
                reason += std::format(L" ({} 0x{:X})",op==0?L"чтение":op==1?L"запись":op==8?L"исполнение":L"доступ",ex.ExceptionInformation[1]);
            }
            break;
        case EXCEPTION_STACK_OVERFLOW: reason=L"Переполнение стека"; break;
        case EXCEPTION_INT_DIVIDE_BY_ZERO: reason=L"Деление на ноль"; break;
        case EXCEPTION_ILLEGAL_INSTRUCTION: reason=L"Недопустимая инструкция"; break;
        case 0xE06D7363: reason=L"Исключение C++"; break;
        case 0xC0000374: reason=L"Повреждение кучи"; break;
        default: reason=L"Исключение";
    }
    return {misc.Flags1 & MINIDUMP_MISC1_PROCESS_ID ? misc.ProcessId : 0,
        std::format(L"{} · 0x{:08X}\n{} · VA 0x{:X} · поток {}",reason,ex.ExceptionCode,where,ip,fault.ThreadId)};
}
