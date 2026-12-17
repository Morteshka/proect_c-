#pragma once
#include <nlohmann/json.hpp>
#include <algorithm>
#include <filesystem>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace tw {
using Json = nlohmann::json;
namespace fs = std::filesystem;
using std::string;
using Words = std::vector<string>;
using Options = std::map<string, string>;

string trim(const string& text);
Words lines(const fs::path& file);
Words tokens(const string& line);
string join(const Words& words, size_t from = 0, const string& separator = " ");
bool matches(const string& text, const string& expression);
bool oneOf(const string& key, std::initializer_list<const char*> values);
bool has(const Words& words, const string& key);
Json number(const string& value, const string& name);
long long integer(const string& value);
bool enabled(string value);
string paragraphs(string text);

struct Args {
    Words words;
    Options opts;
    explicit Args(const Words& input);
    const string& word(size_t index) const;
    bool hasOpt(const string& key) const { return opts.count(key) != 0; }
    string get(const string& key, const string& fallback = {}) const;
    void numbers(Json& output, std::initializer_list<const char*> keys) const;
};

struct References {
    std::set<string> declared;
    std::vector<std::pair<string,int>> used;
};
struct Compiler {
    explicit Compiler(fs::path source);
    void compile();
    void report() const;
    fs::path path;
    Json mission;
    Json voices = Json::array();
    Words warnings;
private:
    int line = 0;
    Words mapRows;
    References tags, objectives, flags, journal, places;
    void fail(const string& message) const;
    string place(const string& text);
    string faction(const string& value);
    Json rules(const Options& opts);
    Json unit(const Words& words, const Options& opts);
    Json who(const Args& args);
    void tag(const string& name);
    void frame(Json& output, const Args& args);
    Json condition(const Words& words);
    Json action(const Args& args);
    void buildMap();
    void validate();
};
}
