// SPDX-License-Identifier: GPL-3.0-or-later
// Actual parser/types, synthetic local configuration only. No database/network
// connection, credentials, Journal, filesystem writes or game engine is used.
#include "../../native/csol/server/persistence/config.hpp"
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <vector>
namespace p=csol::persistence;
unsigned checks{};
void Check(bool value,const char* reason){++checks;if(!value)throw std::runtime_error(reason);}
const std::string Good=R"({"enabled":true,"service":"goldcraft_test","hostAddress":"127.0.0.1","ledger":"12345678-1234-4234-8234-123456789abc","outboxDirectory":"outbox","itemBindings":[{"itemId":1,"asset":"revival"},{"itemId":2,"asset":"retry"}]})";
std::string Replace(std::string input,std::string_view old,std::string_view next){
    const auto at=input.find(old);Check(at!=std::string::npos,"fixture replacement found");input.replace(at,old.size(),next);return input;
}
bool Same(const p::Configuration& a,const p::Configuration& b){return a.enabled==b.enabled&&a.database.service==b.database.service&&
    a.database.hostAddress==b.database.hostAddress&&a.database.ledger==b.database.ledger&&a.database.connectTimeout==b.database.connectTimeout&&
    a.database.queryTimeout==b.database.queryTimeout&&a.outbox==b.outbox&&a.itemBindings==b.itemBindings;}
int main(int argc,char** argv){try{
    Check(argc==2,"template path provided");std::ifstream file(argv[1],std::ios::binary);Check(bool(file),"public disabled template readable");
    const std::string example((std::istreambuf_iterator<char>(file)),{});
    const auto root=std::filesystem::absolute(std::filesystem::path(L"配置专项")/L"私有存档");
    p::Configuration baseline;std::string error="previous-error";
    Check(p::ReadConfiguration(Good,root,baseline,error)&&error.empty(),"valid synthetic numeric config accepted");
    Check(baseline.enabled&&baseline.database.service=="goldcraft_test"&&baseline.database.hostAddress=="127.0.0.1"&&
        baseline.database.ledger.Text()=="12345678-1234-4234-8234-123456789abc"&&baseline.outbox==root/L"outbox"&&
        baseline.itemBindings.size()==2&&baseline.itemBindings.at(1)=="revival","all enabled fields retained");
    Check(baseline.database.connectTimeout.count()==4000&&baseline.database.queryTimeout.count()==4000,"documented timeout defaults");
    const auto rejected=[&](const std::string& json,const std::filesystem::path& directory=std::filesystem::path{}){
        auto value=baseline;std::string reason;
        Check(!p::ReadConfiguration(json,directory.empty()?root:directory,value,reason),"invalid config rejected");
        Check(Same(value,baseline),"failure preserves complete prior configuration");
        Check(!reason.empty()&&reason.find("fixture_secret_never_echo")==reason.npos,"fixed diagnostic omits supplied secrets");
    };
    p::Configuration disabled=baseline;
    Check(p::ReadConfiguration(example,root,disabled,error)&&!disabled.enabled&&error.empty(),"public disabled template accepted without required private values");
    Check(disabled.itemBindings.empty()&&disabled.outbox.empty()&&disabled.database.hostAddress.empty()&&!disabled.database.ledger.Valid(),"disabling clears previous private state");
    Check(p::ReadConfiguration("{\"enabled\":false}",{},disabled,error),"minimal disabled config does not require a directory");
    for(const auto* input:{"", "[1]", "null", "{}", "{\"enabled\":1}", "{\"enabled\":\"true\"}",
        "{\"enabled\":false,\"enabled\":true}", "{\"enabled\":false,\"unknown\":1}", "{\"enabled\":false} garbage"})rejected(input);
    rejected(std::string(65537,' '));
    auto zeroTerminated=Good;zeroTerminated.push_back('\0');zeroTerminated+="invalid trailing text";rejected(zeroTerminated);
    for(const auto* field:{"\"enabled\":true,","\"service\":\"goldcraft_test\",","\"hostAddress\":\"127.0.0.1\",",
        "\"ledger\":\"12345678-1234-4234-8234-123456789abc\",","\"outboxDirectory\":\"outbox\","})rejected(Replace(Good,field,""));
    for(const auto* field:{"service", "hostAddress", "ledger", "outboxDirectory", "itemBindings"}){
        const auto renamed=Replace(Good,"\""+std::string(field)+"\":","\"unknown\":");rejected(renamed);
    }
    for(const auto* bad:{"\"service\":null", "\"service\":\"\"", "\"service\":\"UPPER\"", "\"service\":\"a/b\"", "\"service\":\"fixture_secret_never_echo!\""})
        rejected(Replace(Good,"\"service\":\"goldcraft_test\"",bad));
    for(const auto* host:{"localhost","127.0.0.999","127.0.0.1:5432","","fixture_secret_never_echo"})
        rejected(Replace(Good,"127.0.0.1",host));
    for(const auto* valid:{"::1","2001:db8::1","192.0.2.1"}){
        p::Configuration value;Check(p::ReadConfiguration(Replace(Good,"127.0.0.1",valid),root,value,error)&&value.database.hostAddress==valid,"numeric IPv4/IPv6 parse does not require connecting");
    }
    for(const auto* id:{"00000000-0000-0000-0000-000000000000","1234","12345678-1234-4234-8234-123456789abg","fixture_secret_never_echo"})
        rejected(Replace(Good,"12345678-1234-4234-8234-123456789abc",id));
    for(const auto* path:{"", ".", "..", "../escape", "safe/../../escape", "/absolute", "//server/share", "H:/outside", "H:relative",
        "outbox:stream", "outbox.", "outbox ", "a//b", "a/", "a/./b", "a/../b", "a/stream:data", "a\\\\b", "\\\\\\\\server\\\\share",
        "a?", "a*", "a<", "a>", "a|", "a\\u0000b", "a\\u000ab", "a\\u007fb"})
        rejected(Replace(Good,"\"outbox\"","\""+std::string(path)+"\""));
    rejected(Good,"relative/private");
    p::Configuration unicode;
    Check(p::ReadConfiguration(Replace(Good,"\"outbox\"","\"奖励/待提交\""),root,unicode,error)&&
        unicode.outbox==root/L"奖励"/L"待提交","UTF-8 relative components preserve Chinese directory names");
    const std::string malformed(1,char(0xff));rejected(Replace(Good,"goldcraft_test",malformed));
    for(const auto* key:{"connectTimeoutMilliseconds","queryTimeoutMilliseconds"}){
        for(const auto* number:{"0","99","60001","-1","1.5","null","\"4000\"","4294967296"})
            rejected(Replace(Good,"{","{\""+std::string(key)+"\":"+number+","));
        for(const auto* number:{"100","60000"}){
            p::Configuration value;Check(p::ReadConfiguration(Replace(Good,"{","{\""+std::string(key)+"\":"+number+","),root,value,error),"timeout inclusive boundary accepted");
            Check((std::string_view(key)=="connectTimeoutMilliseconds"?value.database.connectTimeout:value.database.queryTimeout).count()==std::stoi(number),"configured timeout applied exactly");
        }
    }
    const std::string binding="[{\"itemId\":1,\"asset\":\"revival\"},{\"itemId\":2,\"asset\":\"retry\"}]";
    rejected(Replace(Good,",\"itemBindings\":"+binding,""));
    for(const auto* invalid:{"null","{}","[{}]","[{\"itemId\":0,\"asset\":\"revival\"}]","[{\"itemId\":-1,\"asset\":\"revival\"}]",
        "[{\"itemId\":2147483648,\"asset\":\"revival\"}]","[{\"itemId\":1.5,\"asset\":\"revival\"}]",
        "[{\"itemId\":1,\"itemId\":2,\"asset\":\"revival\"}]","[{\"itemId\":1,\"asset\":\"revival\",\"extra\":0}]",
        "[{\"itemId\":1,\"asset\":\"revival\"},{\"itemId\":1,\"asset\":\"retry\"}]",
        "[{\"itemId\":1,\"asset\":\"revival\"},{\"itemId\":2,\"asset\":\"revival\"}]",
        "[{\"itemId\":1,\"asset\":\"\"}]","[{\"itemId\":1,\"asset\":\"invalid/path\"}]"})
        rejected(Replace(Good,binding,invalid));
    std::string bindings="[";for(int i=1;i<=129;++i){if(i>1)bindings+=',';bindings+="{\"itemId\":"+std::to_string(i)+",\"asset\":\"item_"+std::to_string(i)+"\"}";
        if(i==128){p::Configuration value;Check(p::ReadConfiguration(Replace(Good,binding,bindings+"]"),root,value,error)&&value.itemBindings.size()==128,"128 unique item bindings supported");}}
    rejected(Replace(Good,binding,bindings+"]"));
    std::cout<<"persistence configuration checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL "<<checks<<": "<<e.what()<<'\n';return 1;}}
