// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.
//
// Zero Deaths Resolve Sidecar:
// Uses `petgraph` (MIT OR Apache-2.0) for directed dependency graphs,
// Tarjan strongly connected component (SCC) cycle detection, and deterministic
// topological activation planning.
//
// Reads a ResolverRequest JSON object from stdin and writes an immutable
// ResolutionPlan JSON object to stdout (diagnostics strictly to stderr).

mod sat_solver;
mod telemetry;

use petgraph::algo::{tarjan_scc, toposort};
use petgraph::graph::{DiGraph, NodeIndex};
use serde::{Deserialize, Serialize};
use std::collections::{HashMap, HashSet};
use std::io::{self, Read};

#[derive(Debug, Deserialize, Default)]
struct ReqItem {
    id: String,
    #[serde(default)]
    constraint: String,
    #[serde(default)]
    optional: bool,
    #[serde(default)]
    deferred: bool,
}

#[derive(Debug, Deserialize, Default)]
struct ExtInput {
    id: String,
    #[serde(default)]
    #[allow(dead_code)]
    version: String,
    #[serde(default = "default_priority")]
    priority: i32,
    #[serde(default)]
    requires_extensions: Vec<ReqItem>,
    #[serde(default)]
    requires_compilers: Vec<ReqItem>,
    #[serde(default)]
    requires_sdks: Vec<ReqItem>,
    #[serde(default)]
    conflicts_with: Vec<String>,
    #[serde(default)]
    #[allow(dead_code)]
    provides: Vec<String>,
    #[serde(default)]
    owns_targets: Vec<String>,
    #[serde(default)]
    owns_files: Vec<String>,
}

fn default_priority() -> i32 {
    50
}

#[derive(Debug, Deserialize, Default)]
struct ToolchainInput {
    #[allow(dead_code)]
    id: String,
    family: String,
    version: String,
    #[serde(default)]
    sdk_name: String,
    #[serde(default)]
    sdk_version: String,
    #[serde(default = "default_true")]
    complete: bool,
}

fn default_true() -> bool {
    true
}

#[derive(Debug, Deserialize, Default)]
struct ResolverRequest {
    #[serde(default)]
    extensions: Vec<ExtInput>,
    #[serde(default)]
    toolchains: Vec<ToolchainInput>,
}

#[derive(Debug, Serialize)]
struct ConflictItem {
    kind: String,
    severity: String,
    summary: String,
    involved_ids: Vec<String>,
    suggested_actions: Vec<String>,
}

#[derive(Debug, Serialize)]
struct GraphNode {
    id: String,
    kind: String,
    has_conflict: bool,
}

#[derive(Debug, Serialize)]
struct GraphEdge {
    from: String,
    to: String,
    label: String,
    conflict: bool,
}

#[derive(Debug, Serialize)]
struct ResolutionPlan {
    plan_id: String,
    valid: bool,
    summary: String,
    activation_order: Vec<String>,
    cycles: Vec<Vec<String>>,
    conflicts: Vec<ConflictItem>,
    nodes: Vec<GraphNode>,
    edges: Vec<GraphEdge>,
}

fn parse_ver_tuple(v: &str) -> Vec<u32> {
    let mut out = Vec::new();
    let mut cur = String::new();
    for ch in v.chars() {
        if ch.is_ascii_digit() {
            cur.push(ch);
        } else if !cur.is_empty() {
            if let Ok(n) = cur.parse::<u32>() {
                out.push(n);
            }
            cur.clear();
        }
    }
    if !cur.is_empty() {
        if let Ok(n) = cur.parse::<u32>() {
            out.push(n);
        }
    }
    out
}

fn cmp_ver(a: &[u32], b: &[u32]) -> std::cmp::Ordering {
    let n = a.len().max(b.len());
    for i in 0..n {
        let av = *a.get(i).unwrap_or(&0);
        let bv = *b.get(i).unwrap_or(&0);
        if av != bv {
            return av.cmp(&bv);
        }
    }
    std::cmp::Ordering::Equal
}

fn satisfies_constraint(actual: &str, raw_constraint: &str) -> bool {
    let c = raw_constraint.trim();
    if c.is_empty() {
        return true;
    }
    let (op, target) = if let Some(rest) = c.strip_prefix(">=") {
        (">=", rest.trim())
    } else if let Some(rest) = c.strip_prefix("<=") {
        ("<=", rest.trim())
    } else if let Some(rest) = c.strip_prefix("==") {
        ("==", rest.trim())
    } else if let Some(rest) = c.strip_prefix('>') {
        (">", rest.trim())
    } else if let Some(rest) = c.strip_prefix('<') {
        ("<", rest.trim())
    } else if let Some(rest) = c.strip_prefix('=') {
        ("==", rest.trim())
    } else {
        // Bare version means ">= version"; reject unsupported operators like ~=, ^, !=, ~.
        if !c.chars().next().map(|ch| ch.is_ascii_digit()).unwrap_or(false) {
            return false;
        }
        (">=", c)
    };
    if !target.chars().next().map(|ch| ch.is_ascii_digit()).unwrap_or(false) {
        return false;
    }
    if target.chars().any(|ch| !(ch.is_ascii_digit() || ch == '.' || ch == '-' || ch.is_ascii_alphabetic())) {
        return false;
    }
    let a = parse_ver_tuple(actual);
    let b = parse_ver_tuple(target);
    if a.is_empty() || b.is_empty() {
        return false;
    }
    match op {
        ">=" => cmp_ver(&a, &b).is_ge(),
        "<=" => cmp_ver(&a, &b).is_le(),
        "==" => cmp_ver(&a, &b).is_eq(),
        ">" => cmp_ver(&a, &b).is_gt(),
        "<" => cmp_ver(&a, &b).is_lt(),
        _ => false,
    }
}

#[tracing::instrument(skip(req), fields(extensions = req.extensions.len(), toolchains = req.toolchains.len()))]
fn solve(req: &ResolverRequest) -> ResolutionPlan {
    let mut conflicts: Vec<ConflictItem> = Vec::new();
    let mut conflict_nodes: HashSet<String> = HashSet::new();
    let mut edges: Vec<GraphEdge> = Vec::new();
    let mut node_kinds: HashMap<String, String> = HashMap::new();

    let mut ext_ids: HashMap<&str, &ExtInput> = HashMap::new();
    let mut duplicate_ids: Vec<String> = Vec::new();
    for e in &req.extensions {
        if ext_ids.insert(e.id.as_str(), e).is_some() {
            duplicate_ids.push(e.id.clone());
        }
        node_kinds.insert(e.id.clone(), "extension".into());
    }
    for dup in &duplicate_ids {
        conflict_nodes.insert(dup.clone());
        conflicts.push(ConflictItem {
            kind: "duplicate_id".into(),
            severity: "error".into(),
            summary: format!("Duplicate extension id '{}' is registered more than once", dup),
            involved_ids: vec![dup.clone()],
            suggested_actions: vec![
                format!("Remove the duplicate '{}' registration", dup),
                "Keep a single manifest per extension id".into(),
            ],
        });
    }

    // Build petgraph DiGraph of HARD initialization dependencies (edge: dep -> dependent)
    let mut graph = DiGraph::<String, ()>::new();
    let mut idx_map: HashMap<String, NodeIndex> = HashMap::new();
    for e in &req.extensions {
        let ni = graph.add_node(e.id.clone());
        idx_map.insert(e.id.clone(), ni);
    }

    // 1. Extension dependencies & mutual exclusions
    let mut cycles: Vec<Vec<String>> = Vec::new();
    let mut seen_mutex: HashSet<(String, String)> = HashSet::new();
    for e in &req.extensions {
        for dep in &e.requires_extensions {
            let exists = ext_ids.contains_key(dep.id.as_str());
            if !exists {
                if !dep.optional {
                    conflict_nodes.insert(e.id.clone());
                    edges.push(GraphEdge {
                        from: e.id.clone(),
                        to: dep.id.clone(),
                        label: "missing".into(),
                        conflict: true,
                    });
                    node_kinds.entry(dep.id.clone()).or_insert_with(|| "extension".into());
                    conflicts.push(ConflictItem {
                        kind: "missing_dep".into(),
                        severity: "error".into(),
                        summary: format!("{} requires missing extension '{}'", e.id, dep.id),
                        involved_ids: vec![e.id.clone(), dep.id.clone()],
                        suggested_actions: vec![
                            format!("Install '{}'", dep.id),
                            format!("Disable '{}'", e.id),
                        ],
                    });
                }
                continue;
            }
            if !dep.constraint.trim().is_empty() {
                if let Some(target_ext) = ext_ids.get(dep.id.as_str()) {
                    if !satisfies_constraint(&target_ext.version, &dep.constraint) {
                        conflict_nodes.insert(e.id.clone());
                        conflict_nodes.insert(dep.id.clone());
                        edges.push(GraphEdge {
                            from: e.id.clone(),
                            to: dep.id.clone(),
                            label: format!("requires {}", dep.constraint),
                            conflict: true,
                        });
                        conflicts.push(ConflictItem {
                            kind: "version_mismatch".into(),
                            severity: "error".into(),
                            summary: format!(
                                "{} requires {} {} (found version '{}')",
                                e.id, dep.id, dep.constraint, target_ext.version
                            ),
                            involved_ids: vec![e.id.clone(), dep.id.clone()],
                            suggested_actions: vec![
                                format!("Update '{}' to a matching version", dep.id),
                                format!("Relax the constraint in '{}'", e.id),
                            ],
                        });
                        continue;
                    }
                }
            }
            if dep.id == e.id && !dep.deferred {
                conflict_nodes.insert(e.id.clone());
                cycles.push(vec![e.id.clone()]);
                conflicts.push(ConflictItem {
                    kind: "cycle".into(),
                    severity: "error".into(),
                    summary: format!("Hard initialization cycle: {} -> {}", e.id, e.id),
                    involved_ids: vec![e.id.clone()],
                    suggested_actions: vec![
                        "Mark the self-dependency as 'deferred' or remove it".into(),
                        format!("Disable '{}'", e.id),
                    ],
                });
                continue;
            }
            edges.push(GraphEdge {
                from: e.id.clone(),
                to: dep.id.clone(),
                label: if dep.deferred { "deferred".into() } else { "requires".into() },
                conflict: false,
            });
            if !dep.deferred {
                if let (Some(&src), Some(&dst)) = (idx_map.get(&dep.id), idx_map.get(&e.id)) {
                    graph.add_edge(src, dst, ());
                }
            }
        }

        for other in &e.conflicts_with {
            if ext_ids.contains_key(other.as_str()) {
                let pair = if e.id < *other {
                    (e.id.clone(), other.clone())
                } else {
                    (other.clone(), e.id.clone())
                };
                if seen_mutex.insert(pair) {
                    conflict_nodes.insert(e.id.clone());
                    conflict_nodes.insert(other.clone());
                    edges.push(GraphEdge {
                        from: e.id.clone(),
                        to: other.clone(),
                        label: "conflicts".into(),
                        conflict: true,
                    });
                    conflicts.push(ConflictItem {
                        kind: "mutual_exclusion".into(),
                        severity: "error".into(),
                        summary: format!("'{}' and '{}' are mutually exclusive", e.id, other),
                        involved_ids: vec![e.id.clone(), other.clone()],
                        suggested_actions: vec![
                            format!("Keep '{}'", e.id),
                            format!("Keep '{}'", other),
                            "Isolate into separate profiles".into(),
                        ],
                    });
                }
            }
        }
    }

    // 2. Tarjan SCC cycle detection on hard init graph
    for scc in tarjan_scc(&graph) {
        if scc.len() > 1 {
            let mut path: Vec<String> = scc.iter().map(|ni| graph[*ni].clone()).collect();
            path.sort();
            for id in &path {
                conflict_nodes.insert(id.clone());
            }
            let display = format!("{} -> {}", path.join(" -> "), path[0]);
            conflicts.push(ConflictItem {
                kind: "cycle".into(),
                severity: "error".into(),
                summary: format!("Hard initialization cycle: {display}"),
                involved_ids: path.clone(),
                suggested_actions: vec![
                    "Mark one edge as 'deferred' for two-phase startup".into(),
                    "Disable one extension in the cycle".into(),
                ],
            });
            cycles.push(path);
        }
    }

    // 3. Deterministic topological activation ordering (falls back to sorted priority order if cyclic)
    let mut activation_order: Vec<String> = match toposort(&graph, None) {
        Ok(order) => order.into_iter().map(|ni| graph[ni].clone()).collect(),
        Err(_) => {
            let mut sorted: Vec<&ExtInput> = req.extensions.iter().collect();
            sorted.sort_by(|a, b| b.priority.cmp(&a.priority).then(a.id.cmp(&b.id)));
            sorted.into_iter().map(|e| e.id.clone()).collect()
        }
    };
    if activation_order.is_empty() && !req.extensions.is_empty() {
        activation_order = req.extensions.iter().map(|e| e.id.clone()).collect();
    }

    // 4. Target ownership & file collision checks
    let mut target_owners: HashMap<String, Vec<(&str, i32)>> = HashMap::new();
    let mut file_owners: HashMap<String, Vec<&str>> = HashMap::new();
    for e in &req.extensions {
        for t in &e.owns_targets {
            target_owners.entry(t.clone()).or_default().push((e.id.as_str(), e.priority));
            let tnode = format!("target:{t}");
            node_kinds.insert(tnode.clone(), "target".into());
            edges.push(GraphEdge {
                from: e.id.clone(),
                to: tnode,
                label: "owns".into(),
                conflict: false,
            });
        }
        for f in &e.owns_files {
            file_owners.entry(f.clone()).or_default().push(e.id.as_str());
        }
    }

    for (target, mut owners) in target_owners {
        if owners.len() > 1 {
            owners.sort_by(|a, b| b.1.cmp(&a.1));
            let ids: Vec<String> = owners.iter().map(|(id, _)| (*id).to_string()).collect();
            for id in &ids {
                conflict_nodes.insert(id.clone());
            }
            conflicts.push(ConflictItem {
                kind: "target_overlap".into(),
                severity: "error".into(),
                summary: format!(
                    "Duplicate target '{}' owned by {} (highest priority: {})",
                    target,
                    ids.join(", "),
                    ids[0]
                ),
                involved_ids: ids.clone(),
                suggested_actions: vec![
                    format!("Keep highest priority '{}'", ids[0]),
                    "Allow ordered provider chain".into(),
                    "Disable conflicting extension".into(),
                ],
            });
        }
    }

    for (file, owners) in file_owners {
        if owners.len() > 1 {
            let ids: Vec<String> = owners.iter().map(|id| (*id).to_string()).collect();
            for id in &ids {
                conflict_nodes.insert(id.clone());
            }
            conflicts.push(ConflictItem {
                kind: "file_collision".into(),
                severity: "error".into(),
                summary: format!(
                    "File ownership collision on '{}' between {}",
                    file,
                    ids.join(", ")
                ),
                involved_ids: ids,
                suggested_actions: vec![
                    "Isolate both environments".into(),
                    "Expose via named toolchain profiles".into(),
                ],
            });
        }
    }

    // 5. Compiler & SDK capability matching
    for e in &req.extensions {
        for c_req in &e.requires_compilers {
            let want = c_req.id.to_lowercase();
            // Skip non-compiler tool ids (like "cmake") if no matching compiler family exists
            if want == "cmake" || want == "ninja" {
                continue;
            }
            let matching: Vec<&ToolchainInput> = req
                .toolchains
                .iter()
                .filter(|t| t.family.to_lowercase() == want && t.complete)
                .collect();
            let ok = matching
                .iter()
                .any(|t| satisfies_constraint(&t.version, &c_req.constraint));
            let cnode = format!("compiler:{}", c_req.id);
            node_kinds.entry(cnode.clone()).or_insert_with(|| "compiler".into());
            edges.push(GraphEdge {
                from: e.id.clone(),
                to: cnode,
                label: if c_req.constraint.is_empty() {
                    "needs".into()
                } else {
                    c_req.constraint.clone()
                },
                conflict: !ok && !c_req.optional,
            });
            if !ok && !c_req.optional {
                conflict_nodes.insert(e.id.clone());
                conflicts.push(ConflictItem {
                    kind: "version_mismatch".into(),
                    severity: "warning".into(),
                    summary: format!(
                        "{} requires compiler {} {}",
                        e.id, c_req.id, c_req.constraint
                    ),
                    involved_ids: vec![e.id.clone(), c_req.id.clone()],
                    suggested_actions: vec![
                        "Install a matching compiler toolchain".into(),
                        "Switch active toolchain profile".into(),
                    ],
                });
            }
        }

        for s_req in &e.requires_sdks {
            let want = s_req.id.to_lowercase();
            let ok = req.toolchains.iter().any(|t| {
                t.complete
                    && !t.sdk_name.is_empty()
                    && t.sdk_name.to_lowercase().contains(&want)
                    && satisfies_constraint(&t.sdk_version, &s_req.constraint)
            });
            let snode = format!("sdk:{}", s_req.id);
            node_kinds.entry(snode.clone()).or_insert_with(|| "sdk".into());
            edges.push(GraphEdge {
                from: e.id.clone(),
                to: snode,
                label: if s_req.constraint.is_empty() {
                    "needs".into()
                } else {
                    s_req.constraint.clone()
                },
                conflict: !ok && !s_req.optional,
            });
            if !ok && !s_req.optional {
                conflict_nodes.insert(e.id.clone());
                conflicts.push(ConflictItem {
                    kind: "sdk_mismatch".into(),
                    severity: "warning".into(),
                    summary: format!("{} requires SDK {} {}", e.id, s_req.id, s_req.constraint),
                    involved_ids: vec![e.id.clone(), s_req.id.clone()],
                    suggested_actions: vec![
                        "Install matching SDK side-by-side".into(),
                        "Isolate SDK per project profile".into(),
                    ],
                });
            }
        }
    }

    // 6. Run real CDCL SAT solver via `resolvo` for combined version satisfiability
    if let Err(sat_err) = sat_solver::check_satisfiability(req) {
        let mut combined_ids: Vec<String> = Vec::new();
        let sat_resources: HashSet<String> = sat_err.resource_nodes.iter().cloned().collect();
        let sat_exts: HashSet<String> = sat_err.involved_ids.iter().cloned().collect();

        for id in &sat_err.involved_ids {
            conflict_nodes.insert(id.clone());
            if !combined_ids.contains(id) {
                combined_ids.push(id.clone());
            }
        }
        for rn in &sat_err.resource_nodes {
            conflict_nodes.insert(rn.clone());
            node_kinds.entry(rn.clone()).or_insert_with(|| {
                if rn.starts_with("sdk:") {
                    "sdk".into()
                } else {
                    "compiler".into()
                }
            });
            if !combined_ids.contains(rn) {
                combined_ids.push(rn.clone());
            }
        }
        for edge in &mut edges {
            if sat_exts.contains(&edge.from) && sat_resources.contains(&edge.to) {
                edge.conflict = true;
            }
        }
        combined_ids.sort();

        let compact = sat_err
            .explanation
            .lines()
            .map(str::trim)
            .filter(|l| !l.is_empty())
            .take(8)
            .collect::<Vec<_>>()
            .join(" | ");
        conflicts.push(ConflictItem {
            kind: "sat_conflict".into(),
            severity: "error".into(),
            summary: format!("SAT solver explanation: {compact}"),
            involved_ids: combined_ids,
            suggested_actions: vec![
                "Isolate conflicting SDK/compiler versions into separate profiles".into(),
                "Relax incompatible extension version constraints".into(),
            ],
        });
    }

    let mut nodes: Vec<GraphNode> = node_kinds
        .into_iter()
        .map(|(id, kind)| GraphNode {
            has_conflict: conflict_nodes.contains(&id),
            id,
            kind,
        })
        .collect();
    nodes.sort_by(|a, b| a.id.cmp(&b.id));

    let valid = conflicts.iter().all(|c| c.severity != "error");
    let errors = conflicts.iter().filter(|c| c.severity == "error").count();
    let warnings = conflicts.len().saturating_sub(errors);
    let summary = if conflicts.is_empty() {
        format!(
            "Resolved {} extension(s) cleanly (0 conflicts, {} cycle(s)).",
            req.extensions.len(),
            cycles.len()
        )
    } else if valid {
        format!(
            "{} warning(s), {} cycle(s) across {} extension(s).",
            warnings,
            cycles.len(),
            req.extensions.len()
        )
    } else {
        format!(
            "{} conflict(s), {} cycle(s) across {} extension(s).",
            errors,
            cycles.len(),
            req.extensions.len()
        )
    };

    tracing::info!(valid, conflicts = conflicts.len(), cycles = cycles.len(), "resolution plan computed");
    ResolutionPlan {
        plan_id: format!("plan-{}", req.extensions.len()),
        valid,
        summary,
        activation_order,
        cycles,
        conflicts,
        nodes,
        edges,
    }
}

fn main() {
    let _telemetry = telemetry::init("zd-resolve");
    const MAX_INPUT_BYTES: u64 = 8 * 1024 * 1024;
    let mut input = String::new();
    if let Err(e) = io::stdin().lock().take(MAX_INPUT_BYTES + 1).read_to_string(&mut input) {
        eprintln!("[zd-resolve] Failed reading stdin: {e}");
        std::process::exit(1);
    }
    if input.len() as u64 > MAX_INPUT_BYTES {
        eprintln!("[zd-resolve] Request exceeds {MAX_INPUT_BYTES} byte limit");
        std::process::exit(4);
    }
    let cleaned = input.trim_start_matches('\u{feff}');
    let req: ResolverRequest = match serde_json::from_str(cleaned) {
        Ok(r) => r,
        Err(e) => {
            eprintln!("[zd-resolve] Invalid JSON request: {e}");
            std::process::exit(2);
        }
    };
    let plan = solve(&req);
    match serde_json::to_string_pretty(&plan) {
        Ok(out) => println!("{out}"),
        Err(e) => {
            eprintln!("[zd-resolve] Serialization failed: {e}");
            std::process::exit(3);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn detects_hard_init_cycle_and_allows_deferred() {
        let req = ResolverRequest {
            extensions: vec![
                ExtInput {
                    id: "ext.a".into(),
                    requires_extensions: vec![ReqItem {
                        id: "ext.b".into(),
                        ..Default::default()
                    }],
                    ..Default::default()
                },
                ExtInput {
                    id: "ext.b".into(),
                    requires_extensions: vec![ReqItem {
                        id: "ext.a".into(),
                        ..Default::default()
                    }],
                    ..Default::default()
                },
            ],
            toolchains: vec![],
        };
        let plan = solve(&req);
        assert!(!plan.valid);
        assert_eq!(plan.cycles.len(), 1);

        let deferred_req = ResolverRequest {
            extensions: vec![
                ExtInput {
                    id: "ext.a".into(),
                    requires_extensions: vec![ReqItem {
                        id: "ext.b".into(),
                        deferred: true,
                        ..Default::default()
                    }],
                    ..Default::default()
                },
                ExtInput {
                    id: "ext.b".into(),
                    requires_extensions: vec![ReqItem {
                        id: "ext.a".into(),
                        deferred: true,
                        ..Default::default()
                    }],
                    ..Default::default()
                },
            ],
            toolchains: vec![],
        };
        let plan2 = solve(&deferred_req);
        assert!(plan2.valid);
        assert!(plan2.cycles.is_empty());
    }

    #[test]
    fn detects_target_overlap_file_collision_and_mutex() {
        let req = ResolverRequest {
            extensions: vec![
                ExtInput {
                    id: "ext.one".into(),
                    priority: 50,
                    owns_targets: vec!["shader_compiler".into()],
                    owns_files: vec!["bin/clang-format.exe".into()],
                    conflicts_with: vec!["ext.two".into()],
                    ..Default::default()
                },
                ExtInput {
                    id: "ext.two".into(),
                    priority: 70,
                    owns_targets: vec!["shader_compiler".into()],
                    owns_files: vec!["bin/clang-format.exe".into()],
                    ..Default::default()
                },
            ],
            toolchains: vec![],
        };
        let plan = solve(&req);
        assert!(!plan.valid);
        let kinds: HashSet<&str> = plan.conflicts.iter().map(|c| c.kind.as_str()).collect();
        assert!(kinds.contains("target_overlap"));
        assert!(kinds.contains("file_collision"));
        assert!(kinds.contains("mutual_exclusion"));
    }

    #[test]
    fn missing_compiler_reports_warning_without_sat_error() {
        let req = ResolverRequest {
            extensions: vec![ExtInput {
                id: "ext.clang".into(),
                requires_compilers: vec![ReqItem {
                    id: "clang".into(),
                    constraint: ">= 18".into(),
                    ..Default::default()
                }],
                ..Default::default()
            }],
            toolchains: vec![],
        };
        let plan = solve(&req);
        assert!(plan.valid, "missing compiler must not fail the resolution plan");
        assert!(
            !plan.conflicts.iter().any(|c| c.kind == "sat_conflict"),
            "missing compiler must not produce a sat_conflict error"
        );
        assert!(plan
            .conflicts
            .iter()
            .any(|c| c.kind == "version_mismatch" && c.severity == "warning"));
    }

    #[test]
    fn checks_compiler_and_sdk_version_constraints() {
        let req = ResolverRequest {
            extensions: vec![ExtInput {
                id: "ext.vulkan".into(),
                requires_compilers: vec![ReqItem {
                    id: "msvc".into(),
                    constraint: ">= 19.40".into(),
                    ..Default::default()
                }],
                requires_sdks: vec![ReqItem {
                    id: "Windows SDK".into(),
                    constraint: ">= 10.0.26100".into(),
                    ..Default::default()
                }],
                ..Default::default()
            }],
            toolchains: vec![ToolchainInput {
                id: "msvc-19.52".into(),
                family: "msvc".into(),
                version: "19.52.37025".into(),
                sdk_name: "Windows SDK".into(),
                sdk_version: "10.0.26100.0".into(),
                complete: true,
            }],
        };
        let plan = solve(&req);
        assert!(plan.valid);
        assert!(plan.conflicts.is_empty());
    }

    #[test]
    fn incomplete_toolchain_does_not_satisfy_sdk_requirement() {
        let req = ResolverRequest {
            extensions: vec![ExtInput {
                id: "ext.sdkuser".into(),
                requires_sdks: vec![ReqItem {
                    id: "Windows SDK".into(),
                    constraint: ">= 10.0.26100".into(),
                    ..Default::default()
                }],
                ..Default::default()
            }],
            toolchains: vec![ToolchainInput {
                id: "msvc-incomplete".into(),
                family: "msvc".into(),
                version: "19.52.37025".into(),
                sdk_name: "Windows SDK".into(),
                sdk_version: "10.0.26100.0".into(),
                complete: false,
            }],
        };
        let plan = solve(&req);
        assert!(plan.valid, "missing SDK capability must remain a warning");
        assert!(plan
            .conflicts
            .iter()
            .any(|c| c.kind == "sdk_mismatch" && c.severity == "warning"));
    }

    #[test]
    fn resolvo_catches_incompatible_sdk_version_range() {
        let req = ResolverRequest {
            extensions: vec![
                ExtInput {
                    id: "ext.modern".into(),
                    requires_sdks: vec![ReqItem {
                        id: "Windows SDK".into(),
                        constraint: ">= 10.0.26100".into(),
                        ..Default::default()
                    }],
                    ..Default::default()
                },
                ExtInput {
                    id: "ext.legacy".into(),
                    requires_sdks: vec![ReqItem {
                        id: "Windows SDK".into(),
                        constraint: "<= 10.0.22621".into(),
                        ..Default::default()
                    }],
                    ..Default::default()
                },
            ],
            toolchains: vec![ToolchainInput {
                id: "msvc-19.52".into(),
                family: "msvc".into(),
                version: "19.52.37025".into(),
                sdk_name: "Windows SDK".into(),
                sdk_version: "10.0.26100.0".into(),
                complete: true,
            }],
        };
        let err = sat_solver::check_satisfiability(&req);
        assert!(err.is_err(), "expected resolvo SAT solver to report SDK conflict");
    }

    #[test]
    fn solve_highlights_dual_sdk_sat_conflict_nodes_and_edges() {
        let req = ResolverRequest {
            extensions: vec![
                ExtInput {
                    id: "ext.modern".into(),
                    version: "1.0.0".into(),
                    requires_sdks: vec![ReqItem {
                        id: "Windows SDK".into(),
                        constraint: ">=10.0.26100".into(),
                        ..Default::default()
                    }],
                    ..Default::default()
                },
                ExtInput {
                    id: "ext.legacy".into(),
                    version: "1.0.0".into(),
                    requires_sdks: vec![ReqItem {
                        id: "Windows SDK".into(),
                        constraint: "=10.0.22621".into(),
                        ..Default::default()
                    }],
                    ..Default::default()
                },
            ],
            toolchains: vec![
                ToolchainInput {
                    id: "msvc-old".into(),
                    family: "msvc".into(),
                    version: "19.38.0".into(),
                    sdk_name: "Windows SDK".into(),
                    sdk_version: "10.0.22621".into(),
                    complete: true,
                },
                ToolchainInput {
                    id: "msvc-new".into(),
                    family: "msvc".into(),
                    version: "19.42.0".into(),
                    sdk_name: "Windows SDK".into(),
                    sdk_version: "10.0.26100".into(),
                    complete: true,
                },
            ],
        };
        let plan = solve(&req);
        assert!(!plan.valid, "dual-SDK SAT incompatibility must mark plan invalid");
        let sat = plan
            .conflicts
            .iter()
            .find(|c| c.kind == "sat_conflict")
            .expect("expected sat_conflict item");
        assert!(sat.involved_ids.contains(&"ext.modern".to_string()));
        assert!(sat.involved_ids.contains(&"ext.legacy".to_string()));
        assert!(sat.involved_ids.contains(&"sdk:Windows SDK".to_string()));

        for nid in ["ext.modern", "ext.legacy", "sdk:Windows SDK"] {
            let node = plan.nodes.iter().find(|n| n.id == nid).expect("node missing");
            assert!(node.has_conflict, "expected node {nid} highlighted as conflict");
        }
        assert!(plan.edges.iter().all(|e| e.conflict), "expected both SDK edges flagged as conflict");
    }
}
