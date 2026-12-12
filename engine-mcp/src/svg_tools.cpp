/*
 * Copyright (c) 2026 Lewis James Seals Jr.
 *
 * MCP-native SVG Processing
 *
 * Original project implementation and integration.
 * All rights reserved, subject to the repository's
 * applicable license terms.
 */
#include "engine/mcp/svg_tools.hpp"

#include "engine/mcp/svg.hpp"

#include <utility>

namespace engine::mcp {
namespace {
Json str_prop(const char* description, std::size_t max = 262144) {
    Json p = Json::object(); p.set("type", "string"); p.set("description", description);
    p.set("maxLength", static_cast<double>(max)); return p;
}
Json object_schema(Json props, std::initializer_list<const char*> required) {
    Json s = Json::object(); s.set("type", "object"); s.set("properties", std::move(props));
    Json r = Json::array(); for (const char* k : required) r.push(k);
    s.set("required", std::move(r)); s.set("additionalProperties", false); return s;
}
Tool make_tool(const char* name, const char* description, Access access, Json schema,
               std::function<ToolResult(const Json&)> handler) {
    Tool t; t.toolset = "svg"; t.name = name; t.description = description;
    t.access = access; t.input_schema = std::move(schema); t.handler = std::move(handler); return t;
}
const std::string* string_arg(const Json& args, const char* key) {
    const Json* v = args.find(key); return v != nullptr && v->is_string() ? &v->as_string() : nullptr;
}
ToolResult report_result(const svg::Report& r) {
    Json out = Json::object(); out.set("valid", r.valid); out.set("bytes", static_cast<double>(r.bytes));
    out.set("nodes", static_cast<double>(r.nodes)); out.set("width", static_cast<double>(r.width));
    out.set("height", static_cast<double>(r.height)); out.set("error", r.error);
    return ToolResult::text(out.dump());
}
} // namespace

bool SvgSession::create(const std::string& id, std::string source, std::string* error) {
    if (id.empty() || id.size() > 64 || documents_.find(id) != documents_.end()) {
        if (error) *error = "Document ID is empty, too long, or already exists"; return false;
    }
    std::string clean;
    if (!svg::sanitize(source, clean, error)) return false;
    documents_.emplace(id, Entry{std::move(clean), {}, {}});
    return true;
}
const std::string* SvgSession::get(const std::string& id) const noexcept {
    const auto it = documents_.find(id); return it == documents_.end() ? nullptr : &it->second.source;
}
bool SvgSession::replace(const std::string& id, std::string source, std::string* error) {
    auto it = documents_.find(id);
    if (it == documents_.end()) { if (error) *error = "Unknown SVG document"; return false; }
    std::string clean;
    if (!svg::sanitize(source, clean, error)) return false;
    it->second.undo.push_back(it->second.source);
    if (it->second.undo.size() > 64) it->second.undo.erase(it->second.undo.begin());
    it->second.redo.clear(); it->second.source = std::move(clean); return true;
}
bool SvgSession::apply(const std::string& id, const std::vector<svg::Edit>& edits, std::string* error) {
    const auto it = documents_.find(id);
    if (it == documents_.end()) { if (error) *error = "Unknown SVG document"; return false; }
    std::string edited;
    if (!svg::edit(it->second.source, edits, edited, error)) return false;
    it->second.undo.push_back(it->second.source);
    if (it->second.undo.size() > 64) it->second.undo.erase(it->second.undo.begin());
    it->second.redo.clear(); it->second.source = std::move(edited); return true;
}
bool SvgSession::undo(const std::string& id) {
    auto it = documents_.find(id); if (it == documents_.end() || it->second.undo.empty()) return false;
    it->second.redo.push_back(it->second.source); it->second.source = std::move(it->second.undo.back());
    it->second.undo.pop_back(); return true;
}
bool SvgSession::redo(const std::string& id) {
    auto it = documents_.find(id); if (it == documents_.end() || it->second.redo.empty()) return false;
    it->second.undo.push_back(it->second.source); it->second.source = std::move(it->second.redo.back());
    it->second.redo.pop_back(); return true;
}

void register_svg_tools(ToolRegistry& registry, SvgSession& session) {
    Json create_props = Json::object(); create_props.set("document_id", str_prop("Stable document identifier", 64));
    create_props.set("svg", str_prop("Complete editable SVG source"));
    (void)registry.add(make_tool("cinema_create_svg", "Create an editable SVG document from source markup.", Access::Write,
        object_schema(std::move(create_props), {"document_id", "svg"}),
        [&session](const Json& a) { std::string error; const auto id=string_arg(a,"document_id"); const auto src=string_arg(a,"svg");
            if (!id || !src || !session.create(*id,*src,&error)) return ToolResult::error(error.empty()?"Invalid arguments":error);
            return ToolResult::text("SVG document created: "+*id); }));

    Json id_props=Json::object(); id_props.set("document_id",str_prop("Document identifier",64));
    (void)registry.add(make_tool("cinema_get_svg_source","Retrieve the complete editable SVG source.",Access::Read,
        object_schema(id_props,{"document_id"}),[&session](const Json& a) {
            const auto id=string_arg(a,"document_id"); if(!id) return ToolResult::error("document_id is required");
            const auto* src=session.get(*id); return src?ToolResult::text(*src):ToolResult::error("Unknown SVG document"); }));

    Json set_props=Json::object(); set_props.set("document_id",str_prop("Document identifier",64));
    set_props.set("svg",str_prop("Replacement SVG source"));
    (void)registry.add(make_tool("cinema_set_svg_source","Replace source transactionally after validation.",Access::Write,
        object_schema(std::move(set_props),{"document_id","svg"}),[&session](const Json& a) {
            const auto id=string_arg(a,"document_id"); const auto src=string_arg(a,"svg"); std::string error;
            if(!id||!src||!session.replace(*id,*src,&error)) return ToolResult::error(error.empty()?"Invalid arguments":error);
            return ToolResult::text("SVG source updated; previous revision retained."); }));

    Json validate_props=Json::object(); validate_props.set("svg",str_prop("SVG source to validate"));
    (void)registry.add(make_tool("cinema_validate_svg","Validate static SVG source against the server allowlist.",Access::Read,
        object_schema(std::move(validate_props),{"svg"}),[](const Json& a) {
            const auto src=string_arg(a,"svg"); if(!src) return ToolResult::error("svg is required");
            return report_result(svg::validate(*src)); }));

    Json edit_props=Json::object(); edit_props.set("document_id",str_prop("Document identifier",64));
    Json op=Json::object(); op.set("type","object");
    Json op_props=Json::object(); op_props.set("selector",str_prop("#id or element name",128));
    op_props.set("attribute",str_prop("Allowed SVG presentation or geometry attribute",64));
    op_props.set("value",str_prop("New attribute value",4096));
    op.set("properties",std::move(op_props)); Json op_req=Json::array(); op_req.push("selector"); op_req.push("attribute"); op_req.push("value");
    op.set("required",std::move(op_req)); op.set("additionalProperties",false);
    Json arr=Json::object(); arr.set("type","array"); arr.set("minItems",1); arr.set("maxItems",32); arr.set("items",std::move(op));
    edit_props.set("operations",std::move(arr));
    (void)registry.add(make_tool("cinema_edit_svg","Apply transactional element-level SVG attribute edits by ID or element name.",Access::Write,
        object_schema(std::move(edit_props),{"document_id","operations"}),[&session](const Json& a) {
            const auto id=string_arg(a,"document_id"); const Json* ops=a.find("operations");
            if(!id||ops==nullptr||!ops->is_array()) return ToolResult::error("document_id and operations are required");
            std::vector<svg::Edit> edits;
            for(const Json& item:ops->items()) {
                const auto sel=string_arg(item,"selector"), attr=string_arg(item,"attribute"), val=string_arg(item,"value");
                if(!sel||!attr||!val) return ToolResult::error("Each operation needs selector, attribute, and value strings");
                edits.push_back(svg::Edit{*sel,*attr,*val});
            }
            std::string error; if(!session.apply(*id,edits,&error)) return ToolResult::error(error);
            return ToolResult::text("SVG edits committed transactionally.");
        }));

    (void)registry.add(make_tool("cinema_svg_undo","Restore the previous SVG document revision.",Access::Write,
        object_schema(id_props,{"document_id"}),[&session](const Json& a) {
            const auto id=string_arg(a,"document_id"); return id&&session.undo(*id)?ToolResult::text("SVG undo complete"):ToolResult::error("No SVG revision available to undo"); }));
    (void)registry.add(make_tool("cinema_svg_redo","Restore the next SVG document revision.",Access::Write,
        object_schema(id_props,{"document_id"}),[&session](const Json& a) {
            const auto id=string_arg(a,"document_id"); return id&&session.redo(*id)?ToolResult::text("SVG redo complete"):ToolResult::error("No SVG revision available to redo"); }));
}

} // namespace engine::mcp
