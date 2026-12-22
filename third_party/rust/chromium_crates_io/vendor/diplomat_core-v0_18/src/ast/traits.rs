use serde::Serialize;
use syn::spanned::Spanned;

use crate::ast::idents::{FromWithSpan, IntoWithSpan, SpanLocation};
use crate::ast::logging::{create_report, AstReport};
use crate::ast::types::OwnedSpannedTypeName;

use super::docs::Docs;
use super::{Attrs, Ident, LifetimeEnv, Param, PathType, TraitSelfParam, TypeName};

/// A trait declaration in an FFI module.
#[derive(Clone, PartialEq, Eq, Hash, Serialize, Debug)]
#[non_exhaustive]
pub struct Trait {
    pub name: Ident,
    pub lifetimes: LifetimeEnv,
    pub methods: Vec<TraitMethod>,
    pub docs: Docs,
    pub attrs: Attrs,
    pub is_sync: bool,
    pub is_send: bool,
    pub is_static: bool,
}

#[derive(Clone, PartialEq, Eq, Hash, Serialize, Debug)]
#[non_exhaustive]
pub struct TraitMethod {
    pub name: Ident,
    pub abi_name: Ident,
    pub self_param: Option<TraitSelfParam>,
    // corresponds to the types in Function(Vec<Box<TypeName>>, Box<TypeName>)
    // the callback type; except here the params aren't anonymous
    pub params: Vec<Param>,
    pub output_type: Option<OwnedSpannedTypeName>,
    pub lifetimes: LifetimeEnv,
    pub attrs: Attrs,
    pub docs: Docs,
}

impl Trait {
    /// Extract a [`Trait`] metadata value from an AST node.
    pub fn new(trt: &syn::ItemTrait, parent_attrs: &Attrs, module_location: &SpanLocation) -> Self {
        let mut attrs = parent_attrs.clone();
        attrs.add_attrs(&trt.attrs, module_location);

        let mut trait_fcts = Vec::new();

        let self_ident = &trt.ident;
        // TODO check this
        let self_path_trait = PathType::spanned_from(
            &syn::TraitBound {
                paren_token: None,
                modifiers: syn::TraitBoundModifiers::default(),
                lifetimes: None, // todo this is an assumption
                maybe: None,
                path: syn::PathSegment {
                    ident: self_ident.clone(),
                    arguments: syn::PathArguments::None,
                }
                .into(),
            },
            module_location,
        );
        for trait_item in trt.items.iter() {
            if let syn::TraitItem::Fn(fct) = trait_item {
                let mut fct_attrs = attrs.clone();
                fct_attrs.add_attrs(&fct.attrs, module_location);
                // copied from the method parsing
                let fct_ident = &fct.sig.ident;
                let concat_fct_ident = format!("{self_ident}_{fct_ident}");
                let extern_ident = syn::Ident::new(
                    &attrs.abi_rename.apply(concat_fct_ident.into()),
                    fct.sig.ident.span(),
                );

                let all_params = fct
                    .sig
                    .inputs
                    .iter()
                    .filter_map(|a| match a {
                        syn::FnArg::Receiver(_) => None,
                        syn::FnArg::Typed(ref t) => {
                            Some(Param::from_syn(t, self_path_trait.clone(), module_location))
                        }
                    })
                    .collect::<Vec<_>>();

                let self_param = fct.sig.receiver().map(|rec| {
                    TraitSelfParam::from_syn(rec, self_path_trait.clone(), module_location)
                });

                let output_type = match &fct.sig.output {
                    syn::ReturnType::Type(_, return_typ) => Some(TypeName::from_syn(
                        return_typ.as_ref(),
                        Some(self_path_trait.clone()),
                        module_location,
                    )),
                    syn::ReturnType::Default => None,
                };

                let lifetimes = LifetimeEnv::from_trait_item(
                    trait_item,
                    self_param.as_ref(),
                    &all_params[..],
                    output_type.as_ref(),
                );

                trait_fcts.push(TraitMethod {
                    name: fct_ident.spanned_into(module_location),
                    abi_name: (&extern_ident).spanned_into(module_location),
                    self_param,
                    params: all_params,
                    output_type: output_type.map(|ty| OwnedSpannedTypeName {
                        ty,
                        location: Some(fct.sig.output.span().spanned_into(module_location)),
                    }),
                    lifetimes,
                    attrs: fct_attrs,
                    docs: Docs::from_attrs(&fct.attrs, module_location),
                });
            }
        }
        if let Some(where_clause) = trt
            .generics
            .where_clause
            .as_ref()
            .filter(|wc| !wc.predicates.is_empty())
        {
            create_report(AstReport::new(
                "Where clauses are not supported on Diplomat traits.".into(),
                Some(where_clause.span().spanned_into(module_location)),
                "Only std::marker::Send, std::marker::Sync, and 'static supertraits are supported."
                    .into(),
                vec![],
            ));
        }

        let (mut is_sync, mut is_send, mut is_static) = (false, false, false);
        for supertrait in &trt.supertraits {
            match supertrait {
                syn::TypeParamBound::Trait(syn::TraitBound {
                    lifetimes: None,
                    maybe: None,
                    path: syn::Path { segments, .. },
                    ..
                }) if segments.len() == 3
                    && segments.iter().all(|s| s.arguments.is_none())
                    && segments[0].ident == "std"
                    && segments[1].ident == "marker"
                    && (segments[2].ident == "Send" || segments[2].ident == "Sync") =>
                {
                    if segments[2].ident == "Send" {
                        is_send = true;
                    } else {
                        is_sync = true;
                    }
                }
                syn::TypeParamBound::Lifetime(syn::Lifetime { ident, .. }) if ident == "static" => {
                    is_static = true;
                }
                _ => {
                    create_report(AstReport::new(
                        "Unsupported supertrait on Diplomat trait.".into(),
                        Some(supertrait.span().spanned_into(module_location)),
                        "Only std::marker::Send, std::marker::Sync, and 'static are supported."
                            .into(),
                        vec![],
                    ));
                }
            }
        }

        Self {
            name: (&trt.ident).spanned_into(module_location),
            methods: trait_fcts,
            docs: Docs::from_attrs(&trt.attrs, module_location),
            lifetimes: LifetimeEnv::from_trait(trt, module_location), // TODO
            attrs,
            is_send,
            is_sync,
            is_static,
        }
    }
}
