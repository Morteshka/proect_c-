#include "story.hpp"
#include <cctype>
#include <cmath>
#include <fstream>
#include <limits>
#include <regex>

namespace tw {
string trim(const string& text) {
    const auto start = text.find_first_not_of(" \t\n\r");
    return start == string::npos ? "" : text.substr(start, text.find_last_not_of(" \t\n\r") - start + 1);
}
Words lines(const fs::path& file) {
    std::ifstream stream(file, std::ios::binary);
    if (!stream) throw std::runtime_error("Cannot read " + file.u8string());
    Words result;
    for (string line; std::getline(stream, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (result.empty() && line.compare(0, 3, "\xef\xbb\xbf") == 0) line.erase(0,3);
        result.push_back(line);
    }
    if (stream.bad()) throw std::runtime_error("Error reading " + file.u8string());
    return result;
}
string paragraphs(string text) {
    return trim(std::regex_replace(text, std::regex("[ \t]+\n"), "\n"));
}
Words tokens(const string& line) {
    bool quoted = false;
    size_t end = line.size();
    for (size_t i=0; i<line.size(); ++i) {
        if (line[i] == '"') quoted = !quoted;
        if (line[i] == '#' && !quoted) { end=i; break; }
    }
    Words result;
    string word;
    bool started = false;
    quoted = false;
    for (size_t i=0; i<end; ++i) {
        char c = line[i];
        if (c == '"') { quoted = !quoted; started = true; continue; }
        if (c == '\\') {
            if (++i == end) throw std::runtime_error("незавершённое экранирование");
            c = line[i];
            if (quoted && c != '"' && c != '\\') word += '\\';
        } else if (!quoted && std::isspace(static_cast<unsigned char>(c))) {
            if (started) result.push_back(word);
            word.clear(); started = false; continue;
        }
        word += c; started = true;
    }
    if (quoted) throw std::runtime_error("незакрытые кавычки");
    if (started) result.push_back(word);
    return result;
}
string join(const Words& words, size_t from, const string& separator) {
    string text;
    for (size_t i=from; i<words.size(); ++i) {
        if (i != from) text += separator;
        text += words[i];
    }
    return text;
}
bool matches(const string& text, const string& expression) {
    static std::map<string,std::regex> compiled;
    auto rule = compiled.try_emplace(expression, expression);
    return std::regex_match(text, rule.first->second);
}
bool oneOf(const string& key, std::initializer_list<const char*> values) {
    return std::find(values.begin(),values.end(),key) != values.end();
}
bool has(const Words& words,const string& key) {
    return std::find(words.begin(),words.end(),key) != words.end();
}
Json number(const string& value,const string& name) {
    try {
        const string text=trim(value);
        size_t count=0;
        double val=std::stod(text,&count);
        if (count!=text.size() || !std::isfinite(val)) throw std::invalid_argument("number");
        if (std::trunc(val)==val && val>=-9223372036854775808.0 && val<9223372036854775808.0)
            return static_cast<long long>(val);
        return val;
    } catch (const std::exception&) {
        throw std::runtime_error(name+": ожидалось число, а не «"+value+"»");
    }
}
long long integer(const string& value) {
    size_t count=0;
    string text=trim(value);
    auto val=std::stoll(text,&count);
    if (count!=text.size()) throw std::runtime_error("ожидалось целое число: "+value);
    return val;
}
bool enabled(string value) {
    for (auto& c:value) if (c>='A' && c<='Z') c=static_cast<char>(c+'a'-'A');
    return oneOf(value,{"on","true","yes","1","да","ДА","Да","дА"});
}
Args::Args(const Words& input) {
    for (const auto& token:input) {
        const auto eq=token.find('=');
        if (eq!=string::npos && matches(token.substr(0,eq),"[a-z_]+"))
            opts[token.substr(0,eq)]=token.substr(eq+1);
        else words.push_back(token);
    }
}
const string& Args::word(size_t index) const {
    if (index>=words.size()) throw std::runtime_error("недостаточно аргументов: "+join(words));
    return words[index];
}
string Args::get(const string& key,const string& fallback) const {
    auto it=opts.find(key);
    return it==opts.end()?fallback:it->second;
}
void Args::numbers(Json& output,std::initializer_list<const char*> keys) const {
    for(auto key:keys) if(hasOpt(key)) output[key]=number(get(key),key);
}
Compiler::Compiler(fs::path source):path(std::move(source)),mission({
    {"id",nullptr},{"title",""},{"side",nullptr},{"seed",1337},{"rules",Json::object()},
    {"briefing",""},{"speakers",Json::object()},{"places",Json::object()},
    {"units",Json::array()},{"triggers",Json::array()}
}) {}
void Compiler::fail(const string& message) const { throw std::runtime_error(message); }
string Compiler::place(const string& text) {
    if (text.empty() || text[0]!='@') fail("место пишется через @, а не «"+text+"»");
    auto value=text.substr(1);
    places.used.emplace_back(value,line);
    return value;
}
string Compiler::faction(const string& value) {
    if (!oneOf(value,{"player","enemy","ghouls","KL","QD","INF"})) fail("неизвестная сторона «"+value+"»");
    return value;
}
void Compiler::tag(const string& name) { tags.used.emplace_back(name,line); }
Json Compiler::who(const Args& args) {
    if(args.hasOpt("tag")) { auto name=args.get("tag"); tag(name); return {{"tag",name}}; }
    for(size_t i=1; i<args.words.size(); ++i) {
        auto& word=args.words[i];
        if(oneOf(word,{"player","enemy","ghouls","KL","QD","INF"})) return {{"faction",word}};
    }
    fail("укажи tag=имя или сторону"); return {};
}
void Compiler::frame(Json& output,const Args& args) {
    if (!args.hasOpt("frame")) return;
    const auto value=args.get("frame");
    size_t begin=0;
    do {
        auto end=value.find(',',begin);
        tag(value.substr(begin,end==string::npos ? end : end-begin));
        if (end==string::npos) break;
        begin=end+1;
    } while (true);
    output["frame"]=value;
}
Json Compiler::rules(const Options& opts) {
    Json result=Json::object();
    for(const auto& [key,value]:opts) {
        if(!oneOf(key,{"economy","waves","ai","trains","gas","morale","fog","dialogue_camera","auto_grenades","supplies"})) fail("неизвестное правило «"+key+"»");
        result[key]=key=="supplies" ? number(value,key) : Json(enabled(value));
    }
    return result;
}
Json Compiler::unit(const Words& words,const Options& opts) {
    if(words.size()<2) fail("ожидались сторона, класс и @место");
    const auto& kind=words[1];
    Json out={{"faction",faction(words[0])},{"count",1}};
    if(kind=="civilian"||kind=="kid") {
        out["class"]="officer"; out["civ"]=true;
        if(kind=="kid") out["scale"]=0.8;
    } else if(kind=="recruit") { out["class"]="soldier"; out["bare"]=true; }
    else {
        if(!oneOf(kind,{"soldier","officer","medic","engineer","banner","trapper","shield","ghoul"})) fail("неизвестный класс «"+kind+"»");
        out["class"]=kind;
    }
    Words locations;
    string mode;
    bool counted=false;
    for(size_t i=2;i<words.size();++i) {
        const auto& w=words[i];
        if(oneOf(w,{"civ","noselect","wander","immortal","passive"})) out[w]=true;
        if(!counted && matches(w,"x[0-9]+")) { out["count"]=integer(w.substr(1)); counted=true; }
        if(!w.empty() && w.front()=='@') locations.push_back(w);
        if(mode.empty() && oneOf(w,{"move","attack","hold"})) mode=w;
    }
    if(locations.empty()) fail("где появиться? @место");
    out["at"]=place(locations.front());
    for(const auto& [key,value]:opts) {
        if(oneOf(key,{"name","anim","look"})) out[key]=value;
        if(oneOf(key,{"scale","radius"})) out[key]=number(value,key);
        if(key=="practice") {
            if(!oneOf(value,{"rifle","grenade","melee"})) fail("practice: нужно rifle, grenade или melee");
            out[key]=value;
        }
        if(key=="tag") { tags.declared.insert(value); out[key]=value; }
    }
    if(!mode.empty()) {
        out["order"]={{"type",mode}};
        if(mode!="hold") {
            if(locations.size()<2) fail(mode+" куда? второй @место");
            out["order"]["place"]=place(locations[1]);
        }
    }
    return out;
}
}
