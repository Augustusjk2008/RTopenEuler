#include "config.h"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <net/if.h>

namespace rk1::health {
namespace {

std::string trimmed(const std::string &text) {
    const char *blank = " \t\r\n";   // \r: the file may have been edited on Windows
    const size_t first = text.find_first_not_of(blank);
    return first == std::string::npos ? "" : text.substr(first, text.find_last_not_of(blank) - first + 1);
}

bool read_number(const std::string &text, uint32_t least, uint32_t most, uint32_t &value) {
    if (text.empty() || text.size() > 9 || text.find_first_not_of("0123456789") != std::string::npos) {
        return false;
    }
    const auto number = static_cast<uint32_t>(std::strtoul(text.c_str(), nullptr, 10));
    if (number < least || number > most) {
        return false;
    }
    value = number;
    return true;
}

bool read_links(const std::string &text, std::vector<std::string> &links) {
    std::vector<std::string> names;
    for (size_t start = 0; start <= text.size();) {
        const size_t end = std::min(text.find(',', start), text.size());
        const std::string name = trimmed(text.substr(start, end - start));
        start = end + 1;
        if (name.empty() && text.find(',') == std::string::npos) {
            break;   // links= with nothing behind it
        }
        if (name.empty() || name.size() >= IFNAMSIZ || name.find_first_of("/ \t") != std::string::npos || name[0] == '.') {
            return false;
        }
        if (std::find(names.begin(), names.end(), name) == names.end()) {
            names.push_back(name);
        }
    }
    links = names;
    return names.size() <= 16;
}

bool apply(const std::string &key, const std::string &value, Config &config, bool &known) {
    known = true;
    if (key == "sample_interval_ms") {
        return read_number(value, 50, 1000, config.sample_interval_ms);
    }
    if (key == "temperature_limit_c") {
        return read_number(value, 0, 120, config.temperature_limit_c);
    }
    if (key == "data_path") {
        if (!value.empty() && (value[0] != '/' || value.size() >= 64)) {
            return false;
        }
        config.data_path = value;
        return true;
    }
    if (key == "data_min_free_mib") {
        return read_number(value, 0, 100000000, config.data_min_free_mib);
    }
    if (key == "links") {
        return read_links(value, config.links);
    }
    known = false;
    return false;
}

}  // namespace

void load_config(const std::string &path, Config &config, std::vector<std::string> &problems) {
    std::ifstream input(path);
    if (!input) {
        problems.push_back(path + ": " + std::strerror(errno));
        return;
    }
    std::string line;
    for (int number = 1; std::getline(input, line); ++number) {
        const std::string text = trimmed(line.substr(0, line.find('#')));
        if (text.empty()) {
            continue;
        }
        const std::string where = path + ":" + std::to_string(number) + ": ";
        const size_t equals = text.find('=');
        if (equals == std::string::npos) {
            problems.push_back(where + "not KEY=VALUE: " + text);
            continue;
        }
        const std::string key = trimmed(text.substr(0, equals));
        Config changed = config;
        bool known = false;
        if (apply(key, trimmed(text.substr(equals + 1)), changed, known)) {
            config = changed;
        } else {
            problems.push_back(where + (known ? "value not allowed: " : "unknown setting: ") + text);
        }
    }
}

}  // namespace rk1::health
