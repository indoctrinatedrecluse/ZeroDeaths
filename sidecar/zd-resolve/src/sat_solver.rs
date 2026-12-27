// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.
//
// CDCL SAT compatibility solver powered by `resolvo` (BSD-3-Clause, prefix-dev/resolvo).
// Models enabled extensions plus available compiler/SDK installations as solvables
// and derives human-readable explanations for unsatisfiable version combinations.

use crate::{satisfies_constraint, ResolverRequest};
use resolvo::utils::{Pool, VersionSet};
use resolvo::{
    Candidates, Condition, ConditionId, ConditionalRequirement, Dependencies, DependencyProvider,
    HintDependenciesAvailable, Interner, KnownDependencies, NameId, Problem, Requirement,
    SolvableId, Solver, SolverCache, StringId, UnsolvableOrCancelled, VersionSetId,
    VersionSetUnionId,
};
use std::collections::{BTreeSet, HashMap};
use std::fmt::{self, Display, Formatter};

#[derive(Clone, Debug)]
pub struct SatConflict {
    pub explanation: String,
    pub involved_ids: Vec<String>,
    pub resource_nodes: Vec<String>,
}

#[derive(Clone, Debug, PartialEq, Eq, Hash)]
struct StrConstraint(String);

impl Display for StrConstraint {
    fn fmt(&self, f: &mut Formatter<'_>) -> fmt::Result {
        if self.0.is_empty() {
            write!(f, "*")
        } else {
            write!(f, "{}", self.0)
        }
    }
}

impl VersionSet for StrConstraint {
    type V = String;
}

struct ZdProvider {
    pool: Pool<StrConstraint, String>,
    candidates: HashMap<NameId, Vec<SolvableId>>,
    deps: HashMap<SolvableId, Vec<ConditionalRequirement>>,
    constrains: HashMap<SolvableId, Vec<VersionSetId>>,
    solvable_versions: HashMap<SolvableId, String>,
}

impl Interner for ZdProvider {
    type NameId = NameId;
    type SolvableId = SolvableId;

    fn display_solvable(&self, solvable: SolvableId) -> impl Display + '_ {
        self.pool.resolve_solvable(solvable).record.clone()
    }

    fn display_name(&self, name: NameId) -> impl Display + '_ {
        self.pool.resolve_package_name(name).clone()
    }

    fn display_version_set(&self, version_set: VersionSetId) -> impl Display + '_ {
        self.pool.resolve_version_set(version_set).to_string()
    }

    fn display_string(&self, string_id: StringId) -> impl Display + '_ {
        self.pool.resolve_string(string_id).to_string()
    }

    fn version_set_name(&self, version_set: VersionSetId) -> NameId {
        self.pool.resolve_version_set_package_name(version_set)
    }

    fn solvable_name(&self, solvable: SolvableId) -> NameId {
        self.pool.resolve_solvable(solvable).name
    }

    fn version_sets_in_union(
        &self,
        version_set_union: VersionSetUnionId,
    ) -> impl Iterator<Item = VersionSetId> {
        self.pool.resolve_version_set_union(version_set_union)
    }

    fn resolve_condition(&self, condition: ConditionId) -> Condition {
        self.pool.resolve_condition(condition).clone()
    }
}

impl DependencyProvider for ZdProvider {
    async fn filter_candidates(
        &self,
        candidates: &[SolvableId],
        version_set: VersionSetId,
        inverse: bool,
    ) -> Vec<SolvableId> {
        let constraint = self.pool.resolve_version_set(version_set).0.clone();
        candidates
            .iter()
            .copied()
            .filter(|sid| {
                let ver = self
                    .solvable_versions
                    .get(sid)
                    .map(String::as_str)
                    .unwrap_or("");
                let matched = satisfies_constraint(ver, &constraint);
                if inverse { !matched } else { matched }
            })
            .collect()
    }

    async fn get_candidates(&self, name: NameId) -> Option<Candidates<SolvableId>> {
        let list = self.candidates.get(&name)?.clone();
        Some(Candidates {
            candidates: list,
            hint_dependencies_available: HintDependenciesAvailable::All,
            ..Default::default()
        })
    }

    async fn sort_candidates(&self, _solver: &SolverCache<Self>, _solvables: &mut [SolvableId]) {}

    async fn get_dependencies(&self, solvable: SolvableId) -> Dependencies {
        Dependencies::Known(KnownDependencies {
            requirements: self.deps.get(&solvable).cloned().unwrap_or_default(),
            constrains: self.constrains.get(&solvable).cloned().unwrap_or_default(),
        })
    }
}

/// Collects extension and resource node IDs implicated in an unsatisfiable SAT
/// conflict so the IDE conflict graph can highlight every participating node and edge.
fn extract_involved_ids(req: &ResolverRequest, explanation: &str) -> (Vec<String>, Vec<String>) {
    let lower = explanation.to_lowercase();
    let mut ext_ids: BTreeSet<String> = BTreeSet::new();
    let mut res_nodes: BTreeSet<String> = BTreeSet::new();

    for ext in &req.extensions {
        if lower.contains(&ext.id.to_lowercase()) {
            ext_ids.insert(ext.id.clone());
        }
        for c_req in &ext.requires_compilers {
            if c_req.optional {
                continue;
            }
            let fam = c_req.id.to_lowercase();
            if fam == "cmake" || fam == "ninja" {
                continue;
            }
            let key = format!("compiler:{fam}");
            if lower.contains(&key) {
                res_nodes.insert(format!("compiler:{}", c_req.id));
            }
        }
        for s_req in &ext.requires_sdks {
            if s_req.optional {
                continue;
            }
            let key = format!("sdk:{}", s_req.id.to_lowercase());
            if lower.contains(&key) {
                res_nodes.insert(format!("sdk:{}", s_req.id));
            }
        }
    }

    // Ensure *all* extensions competing on a conflicting shared resource are highlighted,
    // even when resolvo's first few lines mention only one side of the incompatibility.
    for res in res_nodes.clone() {
        let lower_res = res.to_lowercase();
        if let Some(target_sdk) = lower_res.strip_prefix("sdk:") {
            let matching_exts: Vec<&str> = req
                .extensions
                .iter()
                .filter(|e| {
                    e.requires_sdks
                        .iter()
                        .any(|s| !s.optional && s.id.to_lowercase() == target_sdk)
                })
                .map(|e| e.id.as_str())
                .collect();
            if matching_exts.len() > 1 {
                for id in matching_exts {
                    ext_ids.insert(id.to_string());
                }
            }
        } else if let Some(target_fam) = lower_res.strip_prefix("compiler:") {
            let matching_exts: Vec<&str> = req
                .extensions
                .iter()
                .filter(|e| {
                    e.requires_compilers
                        .iter()
                        .any(|c| !c.optional && c.id.to_lowercase() == target_fam)
                })
                .map(|e| e.id.as_str())
                .collect();
            if matching_exts.len() > 1 {
                for id in matching_exts {
                    ext_ids.insert(id.to_string());
                }
            }
        }
    }

    (ext_ids.into_iter().collect(), res_nodes.into_iter().collect())
}

/// Runs `resolvo`'s CDCL SAT solver over extension, compiler, and SDK version
/// requirements. Returns `Ok(())` when satisfiable, or `Err(SatConflict)` with
/// `resolvo`'s derived human-readable conflict message and implicated node IDs.
#[tracing::instrument(skip(req), fields(extensions = req.extensions.len(), toolchains = req.toolchains.len()))]
pub fn check_satisfiability(req: &ResolverRequest) -> Result<(), SatConflict> {
    if req.extensions.is_empty() {
        return Ok(());
    }

    let pool = Pool::<StrConstraint, String>::new();
    let mut candidates: HashMap<NameId, Vec<SolvableId>> = HashMap::new();
    let mut deps: HashMap<SolvableId, Vec<ConditionalRequirement>> = HashMap::new();
    let mut root_reqs: Vec<ConditionalRequirement> = Vec::new();
    let mut solvable_versions: HashMap<SolvableId, String> = HashMap::new();
    let mut available_compilers: BTreeSet<String> = BTreeSet::new();
    let mut available_sdks: BTreeSet<String> = BTreeSet::new();

    // Register compiler & SDK resources as solvables (when present)
    for tc in &req.toolchains {
        if !tc.complete {
            continue;
        }
        let compiler_name = tc.family.to_lowercase();
        let cname = pool.intern_package_name(format!("compiler:{compiler_name}"));
        let csol = pool.intern_solvable(cname, tc.version.clone());
        candidates.entry(cname).or_default().push(csol);
        solvable_versions.insert(csol, tc.version.clone());
        available_compilers.insert(compiler_name);

        if !tc.sdk_name.is_empty() && !tc.sdk_version.is_empty() {
            let sdk_name = tc.sdk_name.to_lowercase();
            let sname = pool.intern_package_name(format!("sdk:{sdk_name}"));
            let ssol = pool.intern_solvable(sname, tc.sdk_version.clone());
            candidates.entry(sname).or_default().push(ssol);
            solvable_versions.insert(ssol, tc.sdk_version.clone());
            available_sdks.insert(sdk_name);
        }
    }

    // Register each extension as a solvable with compiler/SDK/extension version constraints
    for ext in &req.extensions {
        let name = pool.intern_package_name(ext.id.clone());
        let ver = if ext.version.is_empty() {
            "1.0.0".to_string()
        } else {
            ext.version.clone()
        };
        let sol = pool.intern_solvable(name, ver.clone());
        candidates.entry(name).or_default().push(sol);
        solvable_versions.insert(sol, ver);

        let mut ext_reqs = Vec::new();
        for c_req in &ext.requires_compilers {
            if c_req.optional {
                continue;
            }
            let fam = c_req.id.to_lowercase();
            if fam == "cmake" || fam == "ninja" || !available_compilers.contains(&fam) {
                // Missing compiler installations are reported as capability warnings;
                // only enforce version constraints against candidates that exist.
                continue;
            }
            let cname = pool.intern_package_name(format!("compiler:{fam}"));
            let vs = pool.intern_version_set(cname, StrConstraint(c_req.constraint.clone()));
            ext_reqs.push(Requirement::Single(vs).into());
        }
        for s_req in &ext.requires_sdks {
            if s_req.optional {
                continue;
            }
            let sdk_name = s_req.id.to_lowercase();
            if !available_sdks.contains(&sdk_name) {
                continue;
            }
            let sname = pool.intern_package_name(format!("sdk:{sdk_name}"));
            let vs = pool.intern_version_set(sname, StrConstraint(s_req.constraint.clone()));
            ext_reqs.push(Requirement::Single(vs).into());
        }
        deps.insert(sol, ext_reqs);

        let root_vs = pool.intern_version_set(name, StrConstraint(String::new()));
        root_reqs.push(Requirement::Single(root_vs).into());
    }

    let provider = ZdProvider {
        pool,
        candidates,
        deps,
        constrains: HashMap::new(),
        solvable_versions,
    };

    let problem = Problem::new().requirements(root_reqs);
    let mut solver = Solver::new(provider);
    match solver.solve(problem) {
        Ok(_) => {
            tracing::debug!("resolvo SAT check passed");
            Ok(())
        }
        Err(UnsolvableOrCancelled::Unsolvable(conflict)) => {
            let explanation = conflict.display_user_friendly(&solver).to_string();
            let (involved_ids, resource_nodes) = extract_involved_ids(req, &explanation);
            tracing::warn!(
                involved = ?involved_ids,
                resources = ?resource_nodes,
                "resolvo SAT check detected unsatisfiable constraints"
            );
            Err(SatConflict {
                explanation,
                involved_ids,
                resource_nodes,
            })
        }
        Err(UnsolvableOrCancelled::Cancelled(_)) => Err(SatConflict {
            explanation: "SAT solver cancelled".into(),
            involved_ids: Vec::new(),
            resource_nodes: Vec::new(),
        }),
    }
}
