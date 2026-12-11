#include "ui/chat-notice.hpp"
#include "core/module.hpp"

namespace {
using namespace managed;
Method noticeCtor{},noticeConvert{},noticeDisplay{};
Klass noticeClass{},chatClass{};
std::string lastNotice;
uint64_t lastNoticeAt=0;
bool installed=false;
}
void PostChatNotice(const std::string& message) {
    // Feed the native local chat history. This is not a chat send request and
    // has no sender, recipient or network action.
    if(!installed||!module||!module->servicesReady||module->stopped||module->stopRequested)return;
    const auto now=GetTickCount64();
    if(message==lastNotice&&now-lastNoticeAt<2000)return;
    lastNotice=message;lastNoticeAt=now;
    try {
        Ref chat(module->FindService("hdl"));
        if(!chat.get()||api.object_get_class(chat.get())!=chatClass)return;
        Ref text(api.string_new(message.c_str())),action(api.object_new(noticeClass));
        unsigned channel=0x200,flags=4;int zero=0;int64_t zero64=0;
        api.Invoke(noticeCtor,action.get(),{&channel,text.get(),&zero64,&zero64,&zero64,nullptr,nullptr,&zero,&zero64,&zero64,nullptr,&flags});
        Ref rendered(api.Invoke(noticeConvert,nullptr,{action.get()}));
        if(rendered.get())api.Invoke(noticeDisplay,chat.get(),{rendered.get()});
    } catch(const std::exception& e) {Log(std::string("CHAT_NOTICE_ERROR ")+e.what());}
}
void InstallChatNotice() {
    const auto verify=[](const char* type,const char* name,int argc,uintptr_t rva) { return api.FindVerified(api.Class("Core.dll","",type),name,argc,rva); };
    noticeClass=api.Class("Core.dll","","cxx");chatClass=api.Class("Core.dll","","hdk");
    noticeCtor=verify("cxx",".ctor",12,0x26BDA70);
    noticeConvert=verify("hdx","bnyc",1,0x21BFA90);
    noticeDisplay=verify("hdk","bntg",1,0x21B0850);
    installed=true;
}
