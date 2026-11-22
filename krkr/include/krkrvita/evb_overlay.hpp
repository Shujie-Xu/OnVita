#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace krkrvita::evb {

inline void fold_path(std::u16string& path) {
    for (auto& c : path)
        if (c >= u'A' && c <= u'Z') c += u'a' - u'A';
}

class OverlayPaths {
public:
    explicit OverlayPaths(std::u16string_view root) : root_(root) {}

    template<class Entries>
    void detect_patch_root(const Entries& entries) {
        const auto first = entries.lower_bound(patch_root);
        patch_ = entries.find(u"krkrpatch.dll") != entries.end() &&
                 first != entries.end() && starts_with(first->first, patch_root);
    }

    template<class Entries>
    std::u16string_view find(const Entries& entries, std::u16string_view name,
                             char16_t archive_delimiter) const {
        if (patch_ && !starts_with(name, u"evb://")) {
            const bool psb = starts_with(name, u"psb://");
            const auto leaf = name.substr(psb ? name.rfind(u'/') + 1 :
                name.find_last_of(u"/>") + 1);
            if (!leaf.empty()) {
                std::u16string key(patch_root);
                if (psb) {
                    const auto resource = name.substr(6);
                    key += resource.substr(0, resource.find(u".pimg"));
                    key += u'/';
                }
                key += leaf;
                fold_path(key);
                const auto found = entries.find(key);
                if (found != entries.end()) return found->first;
            }
        }
        if (const auto member = project_member(name, archive_delimiter)) {
            const auto found = entries.find(*member);
            if (found != entries.end()) return found->first;
        }
        return {};
    }

    template<class Entries, class Add>
    void list_project(const Entries& entries, std::u16string_view path,
                      char16_t archive_delimiter, Add add) const {
        const auto member = project_member(path, archive_delimiter);
        if (!member) return;
        list(entries, *member, add);
        if (patch_ && *member != patch_root) list(entries, patch_root, add);
    }

    template<class Entries, class Add>
    static void list(const Entries& entries, std::u16string_view directory, Add add) {
        if (!directory.empty() && directory.back() != u'/') return;
        for (auto it = entries.lower_bound(directory); it != entries.end() &&
             starts_with(it->first, directory); ++it) {
            const auto name = std::u16string_view(it->first).substr(directory.size());
            if (name.find(u'/') == name.npos) add(name);
        }
    }

    static bool starts_with(std::u16string_view value, std::u16string_view prefix) {
        return value.substr(0, prefix.size()) == prefix;
    }

private:
    std::optional<std::u16string_view> project_member(std::u16string_view path,
                                                      char16_t archive_delimiter) const {
        if (!starts_with(path, root_)) return std::nullopt;
        path.remove_prefix(root_.size());
        if (const auto delim = path.find(archive_delimiter); delim != path.npos) {
            const auto archive = path.substr(0, delim);
            if (archive != u"data.exe" && (archive.size() < 4 ||
                archive.substr(archive.size() - 4) != u".xp3")) return std::nullopt;
            path.remove_prefix(delim + 1);
        }
        return path;
    }

    static constexpr std::u16string_view patch_root = u"project/";
    std::u16string root_;
    bool patch_ = false;
};

} // namespace krkrvita::evb
