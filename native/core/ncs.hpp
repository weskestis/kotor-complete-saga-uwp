// SPDX-License-Identifier: GPL-3.0-or-later
// Odyssey NCS V1.0. Disk operands are big endian. All VM addresses are offsets.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace k1 {
class Resources;
namespace ncs {
using Bytes = std::vector<std::uint8_t>;
using Object = std::uint32_t;
constexpr Object invalid = 0; // Host ID reserved for OBJECT_INVALID
enum class Kind : std::uint8_t {
    Void = 0, Int = 3, Float = 4, String = 5, Object = 6,
    Effect = 16, Event, Location, Talent, Vector = 24, Action = 25
};
struct Vector { float x = 0, y = 0, z = 0; };
struct Value {
    Kind kind = Kind::Void;
    std::int32_t i = 0;
    float f = 0;
    std::string s;
    Object object = invalid; // Also stores opaque host handles for engine types.
    Vector v;
    static Value zero(Kind k) { Value r; r.kind = k; return r; }
    static Value integer(std::int32_t n) { auto r = zero(Kind::Int); r.i = n; return r; }
    static Value real(float n) { auto r = zero(Kind::Float); r.f = n; return r; }
    static Value string(std::string_view s) { auto r = zero(Kind::String); r.s = s; return r; }
    static Value handle(Kind k, Object id) { auto r = zero(k); r.object = id; return r; }
    static Value obj(Object id) { return handle(Kind::Object, id); }
    static Value vector(float x,float y,float z) { auto r = zero(Kind::Vector); r.v = {x,y,z}; return r; }
};
struct Signature {
    std::string name;
    Kind result = Kind::Void;
    std::vector<Kind> args;
    std::vector<std::string> defaults;
};
class Actions {
    std::vector<Signature> functions_;
public:
    explicit Actions(const Resources& db);
    explicit Actions(std::string_view declarations);
    const Signature& at(std::size_t id) const;
    std::size_t size() const noexcept { return functions_.size(); }
    int find(std::string_view name) const noexcept; // -1 if not declared
};

struct Saved;
using Continuation = std::shared_ptr<const Saved>;
// Borrow the captured globals and locals while the continuation is alive.
const std::vector<Value>& captured(const Continuation& saved);
Bytes serialize(const Continuation& saved);
Continuation deserialize(const Bytes& payload,const Actions& actions);
struct Call {
    std::uint16_t id = 0;
    std::string_view name;
    Object self = invalid;
    Kind result = Kind::Void;
    std::vector<Value> args; // Declaration order, missing optional arguments padded.
    Continuation action; // For AssignCommand, DelayCommand and ActionDoCommand.
    std::size_t supplied = 0; // Actual encoded arity, including implicit action.
    std::size_t pc = 0;
};
using Handler = std::function<Value(const Call&)>;
struct Result {
    Value value; // Void for main, Int for a conditional
    std::size_t steps = 0;
};
struct Trace {
    std::size_t pc, stack, base, depth;
    std::uint8_t opcode, qualifier;
};
struct Options {
    std::size_t max_steps = 200000, max_stack = 16384, max_depth = 256;
    std::function<void(const Trace&)> trace;
};
struct Error : std::runtime_error {
    using std::runtime_error::runtime_error;
};
struct Inspection {
    std::size_t instructions = 0;
    std::vector<std::uint16_t> calls; // Command IDs, in on-disk order.
};
class VM {
    const Actions& actions_;
    std::map<std::size_t,std::shared_ptr<const Bytes>> programs_;
    std::size_t program_bytes_=0, action_count_=0;
    Result execute(std::shared_ptr<const Bytes>, Object, const Handler&, const Options&) const;
public:
    explicit VM(const Actions& actions) : actions_(actions) {}
    VM(Actions&&) = delete;
    Inspection inspect(const Bytes& bytes) const;
    Result run(const Bytes& bytes, Object self, const Handler& handler, const Options& options = {}) const;
    Result run_cached(Bytes bytes, Object self, const Handler& handler, const Options& options = {});
    Result resume(const Continuation& saved, Object self, const Handler& handler, const Options& options = {}) const;
};
} // namespace ncs
} // namespace k1
