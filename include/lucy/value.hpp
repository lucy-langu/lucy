#pragma once
#include <initializer_list>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <stdexcept>
#include <variant>
#include <vector>
namespace lucy {
struct Function; struct Class; struct Instance; class Environment; struct NativeObject; struct Nil {}; struct Value;
// Map keeps keys in insertion order (like Python dicts and Ruby hashes).
template <class V>
class OrderedMap {
public:
    using value_type = std::pair<std::string, V>;
    using storage = std::vector<value_type>;
    using iterator = typename storage::iterator;
    using const_iterator = typename storage::const_iterator;

    OrderedMap() = default;
    OrderedMap(std::initializer_list<value_type> items) { for (const auto& item : items) insert_or_assign(item.first, item.second); }

    iterator begin() { return items_.begin(); }
    iterator end() { return items_.end(); }
    const_iterator begin() const { return items_.begin(); }
    const_iterator end() const { return items_.end(); }
    std::size_t size() const { return items_.size(); }
    bool empty() const { return items_.empty(); }
    void clear() { items_.clear(); index_.clear(); }
    std::size_t count(const std::string& key) const { return index_.count(key); }
    iterator find(const std::string& key) {
        const auto it = index_.find(key);
        return it == index_.end() ? items_.end() : items_.begin() + static_cast<std::ptrdiff_t>(it->second);
    }
    const_iterator find(const std::string& key) const {
        const auto it = index_.find(key);
        return it == index_.end() ? items_.end() : items_.begin() + static_cast<std::ptrdiff_t>(it->second);
    }
    V& at(const std::string& key) {
        const auto it = find(key);
        if (it == items_.end()) throw std::out_of_range("key not found");
        return it->second;
    }
    const V& at(const std::string& key) const {
        const auto it = find(key);
        if (it == items_.end()) throw std::out_of_range("key not found");
        return it->second;
    }
    V& operator[](const std::string& key) {
        const auto it = index_.find(key);
        if (it != index_.end()) return items_[it->second].second;
        index_.emplace(key, items_.size());
        items_.emplace_back(key, V());
        return items_.back().second;
    }
    template <class M>
    std::pair<iterator, bool> insert_or_assign(const std::string& key, M&& value) {
        const auto it = index_.find(key);
        if (it != index_.end()) {
            items_[it->second].second = std::forward<M>(value);
            return {items_.begin() + static_cast<std::ptrdiff_t>(it->second), false};
        }
        index_.emplace(key, items_.size());
        items_.emplace_back(key, std::forward<M>(value));
        return {items_.end() - 1, true};
    }
    std::pair<iterator, bool> insert(const value_type& item) {
        const auto it = index_.find(item.first);
        if (it != index_.end()) return {items_.begin() + static_cast<std::ptrdiff_t>(it->second), false};
        return insert_or_assign(item.first, item.second);
    }
    template <class... Args>
    std::pair<iterator, bool> emplace(const std::string& key, Args&&... args) {
        return insert(value_type(key, V(std::forward<Args>(args)...)));
    }
    std::size_t erase(const std::string& key) {
        const auto it = index_.find(key);
        if (it == index_.end()) return 0;
        const std::size_t position = it->second;
        items_.erase(items_.begin() + static_cast<std::ptrdiff_t>(position));
        index_.erase(it);
        for (std::size_t i = position; i < items_.size(); ++i) index_[items_[i].first] = i;
        return 1;
    }

private:
    storage items_;
    std::unordered_map<std::string, std::size_t> index_;
};

using Array=std::vector<Value>; using Map=OrderedMap<Value>;
struct Value {
 using FunctionPtr=std::shared_ptr<Function>; using ClassPtr=std::shared_ptr<Class>; using InstancePtr=std::shared_ptr<Instance>; using MapPtr=std::shared_ptr<Map>; using ArrayPtr=std::shared_ptr<Array>; using NativePtr=std::shared_ptr<NativeObject>;
 std::variant<Nil,bool,long long,double,std::string,ArrayPtr,MapPtr,FunctionPtr,ClassPtr,InstancePtr,NativePtr> data;
 Value():data(Nil{}){} Value(Nil v):data(v){} Value(bool v):data(v){} Value(long long v):data(v){} Value(int v):data((long long)v){} Value(double v):data(v){} Value(std::string v):data(std::move(v)){} Value(const char*v):data(std::string(v)){} Value(Array v):data(std::make_shared<Array>(std::move(v))){} Value(Map v):data(std::make_shared<Map>(std::move(v))){} Value(ArrayPtr v):data(std::move(v)){} Value(MapPtr v):data(std::move(v)){} Value(FunctionPtr v):data(std::move(v)){} Value(ClassPtr v):data(std::move(v)){} Value(InstancePtr v):data(std::move(v)){} Value(NativePtr v):data(std::move(v)){}
 bool is_truthy()const; std::string to_string()const;
 // An instance is printed through its class's to_s() when the interpreter installs a formatter.
 using InstanceFormatter=bool(*)(void*,const Value&,std::string&);
 static void set_instance_formatter(InstanceFormatter formatter,void*owner);
 static void clear_instance_formatter(void*owner); std::string type_name()const; bool is_number()const;
};
}
