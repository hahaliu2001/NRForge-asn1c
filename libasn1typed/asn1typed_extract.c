#include "asn1typed_extract.h"
#include "asn1typed_name.h"
#include <asn1fix_export.h>
#include <asn1_namespace.h>
#include <asn1p_constr.h>
#include <asn1p_integer.h>
#include <asn1p_value.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static asn1p_expr_t *ioc_resolve(asn1p_t *tree, asn1p_expr_t *context,
		asn1p_ref_t *ref);

static void
set_error(char *error, size_t size, const char *format, ...) {
	va_list ap;
	if(!error || !size) return;
	va_start(ap, format);
	vsnprintf(error, size, format, ap);
	va_end(ap);
}

static asn1typed_primitive_kind_e
primitive_from_name(const char *name) {
	if(!name) return ASN1TYPED_PRIMITIVE_INVALID;
	if(!strcmp(name, "NULL")) return ASN1TYPED_PRIMITIVE_NULL;
	if(!strcmp(name, "BOOLEAN")) return ASN1TYPED_PRIMITIVE_BOOLEAN;
	if(!strcmp(name, "INTEGER")) return ASN1TYPED_PRIMITIVE_INTEGER;
	if(!strcmp(name, "UTF8String")) return ASN1TYPED_PRIMITIVE_UTF8_STRING;
	if(!strcmp(name, "PrintableString")) return ASN1TYPED_PRIMITIVE_PRINTABLE_STRING;
	if(!strcmp(name, "VisibleString")) return ASN1TYPED_PRIMITIVE_VISIBLE_STRING;
	if(!strcmp(name, "OCTET STRING")) return ASN1TYPED_PRIMITIVE_OCTET_STRING;
	return ASN1TYPED_PRIMITIVE_INVALID;
}

/* X.691 16.2 strips the trailing zero bits of a BIT STRING with named bits
 * before its SIZE constraint is applied. With one root size the result always
 * has at least that size, so a value of the root size is already in the form
 * the encoding needs and the bit names carry no wire information. Any other
 * named BIT STRING needs a named-bit model, which Typed does not have. */
static int extract_size_constraint(const asn1p_constraint_t *,
	asn1typed_size_constraint_t *, int);

static int
one_root_size(const asn1p_constraint_t *c) {
	asn1typed_size_constraint_t size = {0};
	return c && !extract_size_constraint(c, &size, 1) &&
		size.has_size_constraint && size.lower_bound > 0 &&
		size.lower_bound == size.upper_bound;
}

static int
named_bits_have_one_root_size(const asn1p_expr_t *expr) {
	return one_root_size(expr->constraints) && (!expr->combined_constraints ||
		one_root_size(expr->combined_constraints));
}

static asn1typed_primitive_kind_e
primitive_from_expr(const asn1p_expr_t *expr) {
	if(!expr) return ASN1TYPED_PRIMITIVE_INVALID;
	switch(expr->expr_type) {
	case ASN_BASIC_NULL: return ASN1TYPED_PRIMITIVE_NULL;
	case ASN_BASIC_OBJECT_IDENTIFIER: return ASN1TYPED_PRIMITIVE_OBJECT_IDENTIFIER;
	case ASN_BASIC_BOOLEAN: return ASN1TYPED_PRIMITIVE_BOOLEAN;
	case ASN_BASIC_INTEGER: return ASN1TYPED_PRIMITIVE_INTEGER;
	case ASN_STRING_UTF8String: return ASN1TYPED_PRIMITIVE_UTF8_STRING;
	case ASN_STRING_PrintableString: return ASN1TYPED_PRIMITIVE_PRINTABLE_STRING;
	case ASN_STRING_VisibleString: return ASN1TYPED_PRIMITIVE_VISIBLE_STRING;
	case ASN_BASIC_OCTET_STRING: return ASN1TYPED_PRIMITIVE_OCTET_STRING;
	case ASN_BASIC_BIT_STRING:
		/* Typed has no BIT STRING named-bit model; never silently drop it. */
		return expr->members.tq_head && !named_bits_have_one_root_size(expr) ?
			ASN1TYPED_PRIMITIVE_INVALID : ASN1TYPED_PRIMITIVE_BIT_STRING;
	default: return ASN1TYPED_PRIMITIVE_INVALID;
	}
}

static asn1typed_tag_default_e
module_tag_default(const asn1p_module_t *module) {
	if(!module) return ASN1TYPED_TAG_DEFAULT_UNKNOWN;
	if(module->module_flags & MSF_AUTOMATIC_TAGS)
		return ASN1TYPED_TAG_DEFAULT_AUTOMATIC;
	if(module->module_flags & MSF_IMPLICIT_TAGS)
		return ASN1TYPED_TAG_DEFAULT_IMPLICIT;
	if(module->module_flags & MSF_EXPLICIT_TAGS)
		return ASN1TYPED_TAG_DEFAULT_EXPLICIT;
	/* X.680 13.2: empty TagDefault means EXPLICIT TAGS. */
	if((module->module_flags & MSF_MASK_TAGS) == 0)
		return ASN1TYPED_TAG_DEFAULT_EXPLICIT;
	return ASN1TYPED_TAG_DEFAULT_UNKNOWN;
}

static asn1typed_tag_class_e
owned_tag_class(int tag_class) {
	switch(tag_class) {
	case TC_UNIVERSAL: return ASN1TYPED_TAG_CLASS_UNIVERSAL;
	case TC_APPLICATION: return ASN1TYPED_TAG_CLASS_APPLICATION;
	case TC_CONTEXT_SPECIFIC: return ASN1TYPED_TAG_CLASS_CONTEXT_SPECIFIC;
	case TC_PRIVATE: return ASN1TYPED_TAG_CLASS_PRIVATE;
	default: return ASN1TYPED_TAG_CLASS_UNKNOWN;
	}
}

static int
primitive_accepts_exact_size(asn1typed_primitive_kind_e primitive) {
	return primitive == ASN1TYPED_PRIMITIVE_OCTET_STRING ||
		primitive == ASN1TYPED_PRIMITIVE_BIT_STRING;
}

static int
reject_unowned_inline_constraint(const asn1p_expr_t *expr,
		const char *owner, const char *use, char *error, size_t error_size) {
	if(!expr || !expr->constraints) return 0;
	set_error(error, error_size, "%s.%s: inline constrained type is unsupported",
		owner, use);
	return -1;
}

/* Family-C compatibility: recognize only the fixed-tree representation of
 * one complete ContentsConstraint. The contained type is deliberately not
 * transferred into Typed IR; the owner of this field retains opaque bytes. */
static int
is_opaque_contents_constraint(const asn1p_constraint_t *constraint) {
	const asn1p_constraint_t *contents;
	const asn1p_value_t *contained;
	if(!constraint || constraint->type != ACT_CA_SET ||
		constraint->el_count != 1 || !constraint->elements ||
		constraint->value || constraint->containedSubtype ||
		constraint->range_start || constraint->range_stop ||
		!(contents = constraint->elements[0]) ||
		contents->type != ACT_CT_CTNG || contents->el_count != 0 ||
		contents->elements || contents->containedSubtype ||
		contents->range_start || contents->range_stop ||
		!(contained = contents->value) || contained->type != ATV_TYPE ||
		!contained->value.v_type || contained->value.v_type->expr_type == A1TC_INVALID)
		return 0;
	return 1;
}

static int
constraint_bound(const asn1p_value_t *value, intmax_t *out) {
	if(!value || value->type != ATV_INTEGER) return -1;
#if defined(__SIZEOF_INT128__)
	if(value->value.v_integer < (asn1c_integer_t)INTMAX_MIN ||
		value->value.v_integer > (asn1c_integer_t)INTMAX_MAX) return -1;
#endif
	*out = (intmax_t)value->value.v_integer;
	return 0;
}

/* Accept fixed-tree bounded SIZE forms and the bounded exact OCTET STRING
 * form needed by ordinary NGAP dependencies. */
static int
extract_size_constraint(const asn1p_constraint_t *constraint,
		asn1typed_size_constraint_t *out, int accept_exact_size) {
	const asn1p_constraint_t *size, *set, *list, *range;
	int extensible = 0;
	if(!constraint) return 0;
	if(constraint->type != ACT_CA_SET || constraint->el_count != 1 ||
		!constraint->elements || !(size = constraint->elements[0]) ||
		size->type != ACT_CT_SIZE || size->el_count != 1 || !size->elements ||
		!(set = size->elements[0]) || set->type != ACT_CA_SET ||
		set->el_count != 1 || !set->elements || !(list = set->elements[0]))
		return -1;
	if(list->type == ACT_CA_CSV && list->el_count == 3 && list->elements &&
		list->elements[0] && list->elements[1] && list->elements[2] &&
		list->elements[1]->type == ACT_EL_EXT && !list->elements[1]->el_count &&
		!list->elements[1]->elements && !list->elements[1]->value &&
		!list->elements[1]->range_start && !list->elements[1]->range_stop &&
		!list->elements[1]->containedSubtype) {
		const asn1p_constraint_t *root = list->elements[0], *addition = list->elements[2];
		intmax_t root_lower, root_upper, add_lower, add_upper;
		if(root->el_count || root->elements || root->containedSubtype ||
			addition->el_count || addition->elements || addition->containedSubtype ||
			(root->type == ACT_EL_VALUE && (root->range_start || root->range_stop)) ||
			(root->type == ACT_EL_RANGE && root->value) ||
			(addition->type == ACT_EL_VALUE && (addition->range_start || addition->range_stop)) ||
			(addition->type == ACT_EL_RANGE && addition->value)) return -1;
		if(root->type == ACT_EL_VALUE && accept_exact_size) {
			if(constraint_bound(root->value, &root_lower)) return -1;
			root_upper = root_lower;
		} else if(root->type == ACT_EL_RANGE) {
			if(constraint_bound(root->range_start, &root_lower) || constraint_bound(root->range_stop, &root_upper)) return -1;
		} else return -1;
		if(addition->type == ACT_EL_VALUE) {
			if(constraint_bound(addition->value, &add_lower)) return -1;
			add_upper = add_lower;
		} else if(addition->type == ACT_EL_RANGE) {
			if(constraint_bound(addition->range_start, &add_lower) || constraint_bound(addition->range_stop, &add_upper)) return -1;
		} else return -1;
		if(root_lower < 0 || root_upper < root_lower || add_lower < 0 || add_upper < add_lower) return -1;
		out->has_size_constraint = out->is_extensible = out->has_extension_addition = 1;
		out->lower_bound = root_lower; out->upper_bound = root_upper;
		out->extension_lower_bound = add_lower; out->extension_upper_bound = add_upper;
		return 0;
	}
	if(list->type == ACT_EL_RANGE) {
		range = list;
	} else if(list->type == ACT_CA_CSV && list->elements &&
		list->el_count == 2 && list->elements[0] &&
		list->elements[0]->type == ACT_EL_VALUE && accept_exact_size) {
		const asn1p_constraint_t *extension = list->elements[1];
		intmax_t exact_size;
		if(!extension || extension->type != ACT_EL_EXT ||
			extension->el_count != 0 || extension->elements || extension->value ||
			extension->containedSubtype || extension->range_start ||
			extension->range_stop ||
			constraint_bound(list->elements[0]->value, &exact_size) ||
			exact_size < 0) return -1;
		out->has_size_constraint = 1;
		out->lower_bound = exact_size;
		out->upper_bound = exact_size;
		out->is_extensible = 1;
		return 0;
	} else if(list->type == ACT_CA_CSV && list->elements &&
		(list->el_count == 1 || list->el_count == 2)) {
		range = list->elements[0];
		if(list->el_count == 2) {
			const asn1p_constraint_t *extension = list->elements[1];
			if(!extension || extension->type != ACT_EL_EXT ||
				extension->el_count != 0 || extension->elements ||
				extension->value || extension->containedSubtype ||
				extension->range_start || extension->range_stop) return -1;
			extensible = 1;
		}
	} else if(list->type == ACT_EL_VALUE && accept_exact_size) {
		intmax_t exact_size;
		if(constraint_bound(list->value, &exact_size) || exact_size < 0)
			return -1;
		out->has_size_constraint = 1;
		out->lower_bound = exact_size;
		out->upper_bound = exact_size;
		out->is_extensible = 0;
		return 0;
	} else {
		return -1;
	}
	if(!range || range->range_start == NULL ||
		range->range_stop == NULL ||
		constraint_bound(range->range_start, &out->lower_bound) ||
		constraint_bound(range->range_stop, &out->upper_bound) ||
		out->lower_bound > out->upper_bound) return -1;
	out->has_size_constraint = 1;
	out->is_extensible = extensible;
	return 0;
}

/* Bound bodies may retain direct named INTEGER constraints. Normalize only a
 * direct named integer constant here; Typed IR stores the exact closed range
 * numerically and does not retain parser nodes. */
static int
bound_body_constraint_value(asn1p_t *tree, asn1p_expr_t *context,
		const asn1p_value_t *value, intmax_t *out) {
	asn1p_expr_t *resolved;
	asn1p_ref_t *ref;
	asn1p_value_t integer;
	if(!value) return -1;
	if(value->type == ATV_INTEGER) return constraint_bound(value, out);
	if(value->type != ATV_REFERENCED || !(ref = value->value.reference) ||
		ref->comp_count != 1 || !ref->components ||
		!ref->components[0].name || !ref->components[0].name[0]) return -1;
	resolved = ioc_resolve(tree, context, ref);
	if(!resolved || resolved->meta_type != AMT_VALUE || !resolved->value ||
		resolved->value->type != ATV_INTEGER) return -1;
	memset(&integer, 0, sizeof(integer));
	integer.type = ATV_INTEGER;
	integer.value.v_integer = resolved->value->value.v_integer;
	return constraint_bound(&integer, out);
}

/* Exact bounded SIZE form for the newly owned bound SEQUENCE OF body. */
static int
extract_bound_body_size_constraint(asn1p_t *tree, asn1p_expr_t *context,
		const asn1p_constraint_t *constraint,
		asn1typed_size_constraint_t *out) {
	const asn1p_constraint_t *size, *set, *list, *range;
	int extensible = 0;
	if(!constraint || constraint->type != ACT_CA_SET ||
		constraint->el_count != 1 || !constraint->elements ||
		!(size = constraint->elements[0]) || size->type != ACT_CT_SIZE ||
		size->el_count != 1 || !size->elements ||
		!(set = size->elements[0]) || set->type != ACT_CA_SET ||
		set->el_count != 1 || !set->elements || !(list = set->elements[0]))
		return -1;
	if(list->type == ACT_EL_RANGE) {
		range = list;
	} else if(list->type == ACT_CA_CSV && list->elements &&
		(list->el_count == 1 || list->el_count == 2)) {
		range = list->elements[0];
		if(list->el_count == 2) {
			const asn1p_constraint_t *extension = list->elements[1];
			if(!extension || extension->type != ACT_EL_EXT) return -1;
			extensible = 1;
		}
	} else {
		return -1;
	}
	if(!range || range->type != ACT_EL_RANGE ||
		!range->range_start || !range->range_stop ||
		bound_body_constraint_value(tree, context, range->range_start,
			&out->lower_bound) ||
		bound_body_constraint_value(tree, context, range->range_stop,
			&out->upper_bound) || out->lower_bound > out->upper_bound)
		return -1;
	out->has_size_constraint = 1;
	out->is_extensible = extensible;
	return 0;
}

typedef struct integer_interval_list_s {
	asn1typed_integer_interval_t *items;
	size_t count;
	size_t capacity;
} integer_interval_list_t;

static int
integer_interval_append(integer_interval_list_t *list, intmax_t lower,
		intmax_t upper) {
	asn1typed_integer_interval_t *grown;
	size_t capacity;
	if(lower > upper || list->count == SIZE_MAX / sizeof(*list->items)) return -1;
	if(list->count == list->capacity) {
		capacity = list->capacity ? list->capacity * 2 : 4;
		if(capacity < list->capacity || capacity > SIZE_MAX / sizeof(*list->items))
			capacity = list->count + 1;
		if(capacity > SIZE_MAX / sizeof(*list->items)) return -1;
		grown = (asn1typed_integer_interval_t *)realloc(list->items,
			capacity * sizeof(*list->items));
		if(!grown) return -1;
		list->items = grown;
		list->capacity = capacity;
	}
	list->items[list->count].lower_bound = lower;
	list->items[list->count].upper_bound = upper;
	++list->count;
	return 0;
}

static int
integer_interval_compare(const void *left, const void *right) {
	const asn1typed_integer_interval_t *a =
		(const asn1typed_integer_interval_t *)left;
	const asn1typed_integer_interval_t *b =
		(const asn1typed_integer_interval_t *)right;
	if(a->lower_bound < b->lower_bound) return -1;
	if(a->lower_bound > b->lower_bound) return 1;
	if(a->upper_bound < b->upper_bound) return -1;
	if(a->upper_bound > b->upper_bound) return 1;
	return 0;
}

static int
integer_constraint_node_empty(const asn1p_constraint_t *node) {
	return node && !node->value && !node->containedSubtype &&
		!node->range_start && !node->range_stop;
}

static int
integer_constraint_leaf(const asn1p_constraint_t *node) {
	return node && !node->elements && !node->el_size;
}

static int
collect_integer_union_terms(const asn1p_constraint_t *node,
		integer_interval_list_t *terms) {
	intmax_t lower, upper;
	if(!node || node->containedSubtype) return -1;
	if(node->type == ACT_CA_UNI) {
		unsigned int i;
		if(node->value || node->range_start || node->range_stop ||
			node->el_count < 2 || !node->elements ||
			node->el_size < node->el_count) return -1;
		for(i = 0; i < node->el_count; ++i)
			if(!node->elements[i] ||
				collect_integer_union_terms(node->elements[i], terms)) return -1;
		return 0;
	}
	if(node->el_count != 0 || !integer_constraint_leaf(node)) return -1;
	if(node->type == ACT_EL_RANGE) {
		if(node->value || !node->range_start || !node->range_stop ||
			constraint_bound(node->range_start, &lower) ||
			constraint_bound(node->range_stop, &upper) || lower > upper)
			return -1;
		return integer_interval_append(terms, lower, upper);
	}
	if(node->type == ACT_EL_VALUE) {
		if(node->range_start || node->range_stop || !node->value ||
			node->value->type != ATV_INTEGER ||
			constraint_bound(node->value, &lower)) return -1;
		return integer_interval_append(terms, lower, lower);
	}
	return -1;
}

/* Keep the original inline representation for a simple range. For a bounded
 * UNION, collect into temporary storage, normalize, then publish atomically. */
/* Unsigned endpoints stay owned without narrowing through intmax_t. */
static int
constraint_unsigned_bound(const asn1p_value_t *value, uint64_t *out) {
    if(!value || value->type != ATV_INTEGER || value->value.v_integer < 0) return -1;
#if defined(HAVE_128_BIT_INT) && HAVE_128_BIT_INT
    if(value->value.v_integer > (asn1c_integer_t)UINT64_MAX) return -1;
#endif
    *out = (uint64_t)value->value.v_integer;
    return 0;
}

static int
extract_integer_value_range(const asn1p_constraint_t *constraint,
		asn1typed_integer_value_range_t *out) {
	const asn1p_constraint_t *list, *root, *range;
	asn1p_constraint_t single_value_range;
	integer_interval_list_t terms = {0};
	asn1typed_integer_value_range_t pending = {0};
	int extensible = 0;
	size_t i, normalized;
	if(!constraint) return 0;
	if(!out || constraint->type != ACT_CA_SET || constraint->el_count != 1 ||
		!constraint->elements || constraint->el_size < constraint->el_count ||
		!(list = constraint->elements[0]) ||
		!integer_constraint_node_empty(constraint)) return -1;
	/* Retain explicit known additions separately from the PER-visible root. */
	if(list->type == ACT_CA_CSV && list->el_count == 3) {
		asn1p_constraint_t root_set = *constraint, root_list = *list, addition_set = *constraint, single = {0};
		asn1p_constraint_t *root_child = &root_list, *addition_child;
		asn1typed_integer_value_range_t addition = {0};
		if(!list->elements || list->el_size < 3 || !integer_constraint_node_empty(list) ||
			!(addition_child = list->elements[2])) return -1;
        if(addition_child->type == ACT_EL_VALUE && !addition_child->el_count && integer_constraint_leaf(addition_child) &&
            !addition_child->range_start && !addition_child->range_stop && !addition_child->containedSubtype) {
            single = *addition_child; single.type = ACT_EL_RANGE;
            single.range_start = single.range_stop = single.value; single.value = NULL; addition_child = &single;
        }
		root_list.el_count = 2; root_set.elements = &root_child;
		addition_set.elements = &addition_child;
		if(extract_integer_value_range(&root_set, &pending) ||
			extract_integer_value_range(&addition_set, &addition) ||
			!addition.has_value_range || addition.is_extensible || addition.unsigned_bounds) {
			free(pending.tail); free(pending.extension_additions); free(addition.tail); free(addition.extension_additions); return -1;
		}
		pending.extension_addition_count = addition.tail_count + 1;
		pending.extension_additions = malloc(pending.extension_addition_count * sizeof(*pending.extension_additions));
		if(!pending.extension_additions) { free(pending.tail); free(pending.extension_additions); free(addition.tail); free(addition.extension_additions); return -1; }
		pending.extension_additions[0].lower_bound = addition.lower_bound;
		pending.extension_additions[0].upper_bound = addition.upper_bound;
		if(addition.tail_count) memcpy(pending.extension_additions + 1, addition.tail, addition.tail_count * sizeof(*addition.tail));
		free(addition.tail); *out = pending; return 0;
	}
	root = list;
	if(list->type == ACT_CA_CSV) {
		if(list->el_count != 2 || !list->elements ||
			list->el_size < list->el_count || !list->elements[0] ||
			!list->elements[1] || !integer_constraint_node_empty(list) ||
			list->elements[1]->type != ACT_EL_EXT ||
			list->elements[1]->el_count != 0 ||
			!integer_constraint_leaf(list->elements[1]) ||
			!integer_constraint_node_empty(list->elements[1])) return -1;
		root = list->elements[0];
		extensible = 1;
	}
	/* A closed solitary root value has the same owned domain as [v,v].
	 * Normalize a read-only local view; never rewrite parser/fixer nodes or
	 * accept an extensible single-value root through this new path. */
	if(!extensible && root->type == ACT_EL_VALUE) {
		if(root->el_count || !integer_constraint_leaf(root) ||
			!root->value || root->value->type != ATV_INTEGER ||
			root->range_start || root->range_stop || root->containedSubtype)
			return -1;
		single_value_range = *root;
		single_value_range.type = ACT_EL_RANGE;
		single_value_range.range_start = single_value_range.range_stop = root->value;
		single_value_range.value = NULL;
		root = &single_value_range;
	}
	if(root->type == ACT_EL_RANGE) {
		range = root;
        if(!extensible && range->el_count == 0 && integer_constraint_leaf(range) &&
           !range->value && !range->containedSubtype && range->range_start && range->range_stop) {
            uint64_t lo, hi;
            if(!constraint_unsigned_bound(range->range_start, &lo) &&
               !constraint_unsigned_bound(range->range_stop, &hi) && hi > (uint64_t)INTMAX_MAX) {
                if(lo > hi) return -1;
                pending.has_value_range = 1; pending.unsigned_bounds = 1;
                pending.unsigned_lower_bound = lo; pending.unsigned_upper_bound = hi;
                *out = pending; return 0;
            }
        }
		if(range->el_count != 0 || !integer_constraint_leaf(range) ||
			range->value || range->containedSubtype ||
			!range->range_start || !range->range_stop ||
			constraint_bound(range->range_start, &pending.lower_bound) ||
			constraint_bound(range->range_stop, &pending.upper_bound) ||
			pending.lower_bound > pending.upper_bound) return -1;
		pending.has_value_range = 1;
		pending.is_extensible = extensible;
		*out = pending;
		return 0;
	}
	if(root->type != ACT_CA_UNI ||
		collect_integer_union_terms(root, &terms) || terms.count < 2) {
		free(terms.items);
		return -1;
	}
	qsort(terms.items, terms.count, sizeof(*terms.items),
		integer_interval_compare);
	normalized = 0;
	for(i = 0; i < terms.count; ++i) {
		asn1typed_integer_interval_t next = terms.items[i];
		if(normalized) {
			asn1typed_integer_interval_t *previous = &terms.items[normalized - 1];
			int adjacent = previous->upper_bound != INTMAX_MAX &&
				next.lower_bound == previous->upper_bound + 1;
			if(next.lower_bound <= previous->upper_bound || adjacent) {
				if(next.upper_bound > previous->upper_bound)
					previous->upper_bound = next.upper_bound;
				continue;
			}
		}
		terms.items[normalized++] = next;
	}
	if(!normalized || normalized - 1 > SIZE_MAX / sizeof(*pending.tail)) {
		free(terms.items);
		return -1;
	}
	pending.has_value_range = 1;
	pending.lower_bound = terms.items[0].lower_bound;
	pending.upper_bound = terms.items[0].upper_bound;
	pending.is_extensible = extensible;
	pending.tail_count = normalized - 1;
	if(pending.tail_count) {
		pending.tail = (asn1typed_integer_interval_t *)malloc(
			pending.tail_count * sizeof(*pending.tail));
		if(!pending.tail) {
			free(terms.items);
			return -1;
		}
		memcpy(pending.tail, terms.items + 1,
			pending.tail_count * sizeof(*pending.tail));
	}
	free(terms.items);
	*out = pending;
	return 0;
}

static const char *
reference_name(const asn1p_expr_t *expr) {
	if(!expr || !expr->reference || expr->reference->comp_count != 1) return NULL;
	return expr->reference->components[0].name;
}

static asn1p_expr_t *
referenced_type(asn1p_expr_t *expr) {
	if(!expr || expr->expr_type != A1TC_REFERENCE || !expr->reference) return NULL;
	return expr->reference->ref_expr;
}

static asn1typed_type_kind_e
kind_of_type(asn1p_expr_t *expr) {
	if(!expr) return (asn1typed_type_kind_e)-1;
	if(primitive_from_name(reference_name(expr)) != ASN1TYPED_PRIMITIVE_INVALID)
		return ASN1TYPED_TYPE_PRIMITIVE;
	switch(expr->expr_type) {
	case ASN_CONSTR_SEQUENCE: return ASN1TYPED_TYPE_SEQUENCE;
	case ASN_CONSTR_SEQUENCE_OF: return ASN1TYPED_TYPE_SEQUENCE_OF;
	case ASN_CONSTR_CHOICE: return ASN1TYPED_TYPE_CHOICE;
	case ASN_BASIC_ENUMERATED: return ASN1TYPED_TYPE_ENUMERATED;
	default:
		if(primitive_from_expr(expr) != ASN1TYPED_PRIMITIVE_INVALID)
			return ASN1TYPED_TYPE_PRIMITIVE;
		return (asn1typed_type_kind_e)-1;
	}
}

static asn1p_expr_t *
terminal_type(asn1p_expr_t *expr) {
	unsigned hops;
	for(hops = 0; expr && hops < 128; ++hops) {
		asn1p_expr_t *next;
		if(expr->expr_type != A1TC_REFERENCE) return expr;
		if(primitive_from_name(reference_name(expr)) != ASN1TYPED_PRIMITIVE_INVALID)
			return expr;
		next = referenced_type(expr);
		if(!next || next == expr) return NULL;
		expr = next;
	}
	return NULL;
}

/* A use-site keeps its named identity, but SIZE is effective at this site.
 * Anonymous declarations cannot acquire otherwise unowned combined residue. */
static int
use_size_tree_clean(const asn1p_constraint_t *c, unsigned depth) {
	unsigned i;
	if(!c || depth > 32 || c->containedSubtype ||
		(!c->el_count && c->elements) ||
		(c->value && c->type != ACT_EL_VALUE) ||
		((c->range_start || c->range_stop) && c->type != ACT_EL_RANGE) ||
		(c->el_count && !c->elements)) return 0;
	if((c->type == ACT_EL_VALUE || c->type == ACT_EL_RANGE || c->type == ACT_EL_EXT)
		&& (c->el_count || c->elements)) return 0;
	for(i = 0; i < c->el_count; ++i)
		if(!use_size_tree_clean(c->elements[i], depth + 1)) return 0;
	return 1;
}
/* Detect Contents at every primitive alias layer before the regular SIZE
 * fallback. Otherwise a plain terminal OCTET STRING could conceal Contents
 * declared on an intermediate alias when outer fixed evidence is missing. */
static int
opaque_contents_declaration(asn1p_expr_t *decl, asn1p_expr_t *body) {
    asn1p_expr_t *alias = decl;
    const asn1p_constraint_t *effective = decl->combined_constraints ?
        decl->combined_constraints : decl->constraints;
    int seen = 0, valid = is_opaque_contents_constraint(effective);
    unsigned hops;
    for(hops = 0; alias && hops < 128; ++hops) {
        if(is_opaque_contents_constraint(alias->constraints) ||
                is_opaque_contents_constraint(alias->combined_constraints)) seen = 1;
        if((alias->constraints && !is_opaque_contents_constraint(alias->constraints)) ||
                (alias->combined_constraints && !is_opaque_contents_constraint(alias->combined_constraints))) valid = 0;
        if(alias == body) return seen ? (valid ? 1 : -1) : 0;
        alias = referenced_type(alias);
    }
    return -1;
}

static int
extract_effective_use_size(const asn1p_constraint_t *c,
		asn1typed_size_constraint_t *out, int named) {
	unsigned i;
	if(!use_size_tree_clean(c, 0)) return -1;
	if(!named || c->type != ACT_CA_SET || c->el_count <= 1)
		return extract_size_constraint(c, out, 1);
	/* Fixer preserves inherited and use-site SIZE as sibling SET clauses.
	 * Accept only the intersection of individually bounded nonextensible
	 * SIZE clauses; this is not a generic constraint expression evaluator. */
	for(i = 0; i < c->el_count; ++i) {
		asn1p_constraint_t wrapper = *c;
		asn1p_constraint_t *child = c->elements[i];
		asn1typed_size_constraint_t part = {0};
		wrapper.el_count = 1; wrapper.elements = &child;
		if(extract_size_constraint(&wrapper, &part, 1) ||
			!part.has_size_constraint || part.lower_bound < 0) return -1;
		if(i == 0) *out = part;
		else {
			if(part.is_extensible || out->is_extensible) {
				if(part.is_extensible && out->is_extensible) {
					if(part.lower_bound != out->lower_bound || part.upper_bound != out->upper_bound ||
						part.has_extension_addition != out->has_extension_addition ||
						part.extension_lower_bound != out->extension_lower_bound || part.extension_upper_bound != out->extension_upper_bound) return -1;
					continue;
				}
				/* Intersecting an open extension with a closed root-only SIZE:
				 * accept only a closed subset of the other root. */
				asn1typed_size_constraint_t closed = part.is_extensible ? *out : part;
				asn1typed_size_constraint_t open = part.is_extensible ? part : *out;
				if(closed.lower_bound < open.lower_bound || closed.upper_bound > open.upper_bound) return -1;
				*out = closed; continue;
			}
			if(part.lower_bound > out->lower_bound) out->lower_bound = part.lower_bound;
			if(part.upper_bound < out->upper_bound) out->upper_bound = part.upper_bound;
		}
	}
	return out->lower_bound <= out->upper_bound ? 0 : -1;
}
static int
extract_octet_bit_use_size(asn1p_expr_t *expr,
		asn1typed_size_constraint_t *out) {
	asn1typed_size_constraint_t declared = {0}, effective = {0};
	int named = expr->expr_type == A1TC_REFERENCE;
	if(!expr->constraints || extract_effective_use_size(expr->constraints, &declared, 0)
		|| !declared.has_size_constraint) return -1;
	effective = declared;
	if(expr->combined_constraints &&
		extract_effective_use_size(expr->combined_constraints, &effective, named)) return -1;
	if(!effective.has_size_constraint || effective.lower_bound < declared.lower_bound
		|| effective.upper_bound > declared.upper_bound
		|| effective.is_extensible != declared.is_extensible) return -1;
	if(!named && (effective.lower_bound != declared.lower_bound
		|| effective.upper_bound != declared.upper_bound)) return -1;
	*out = effective;
	return 0;
}

static int
extract_effective_use_integer(const asn1p_constraint_t *c,
		asn1typed_integer_value_range_t *out, int named) {
	unsigned i;
	if(!named || !c || c->type != ACT_CA_SET || c->el_count <= 1)
		return extract_integer_value_range(c, out);
	if(!c->elements || c->el_size < c->el_count ||
		!integer_constraint_node_empty(c)) return -1;
	for(i = 0; i < c->el_count; ++i) {
		asn1p_constraint_t wrapper = *c;
		asn1p_constraint_t *child = c->elements[i];
		asn1typed_integer_value_range_t part = {0};
		wrapper.el_count = 1; wrapper.elements = &child;
		if(extract_integer_value_range(&wrapper, &part) || !part.has_value_range ||
			part.is_extensible || part.tail || part.tail_count) {
			free(part.tail); free(part.extension_additions); return -1;
		}
		if(i == 0) *out = part;
        else if(out->unsigned_bounds || part.unsigned_bounds) {
            uint64_t lo, hi;
            if((!out->unsigned_bounds && out->lower_bound < 0) ||
               (!part.unsigned_bounds && part.lower_bound < 0)) return -1;
            lo = part.unsigned_bounds ? part.unsigned_lower_bound : (uint64_t)part.lower_bound;
            hi = part.unsigned_bounds ? part.unsigned_upper_bound : (uint64_t)part.upper_bound;
            if(!out->unsigned_bounds) {
                out->unsigned_lower_bound = (uint64_t)out->lower_bound;
                out->unsigned_upper_bound = (uint64_t)out->upper_bound;
                out->lower_bound = out->upper_bound = 0; out->unsigned_bounds = 1;
            }
            if(lo > out->unsigned_lower_bound) out->unsigned_lower_bound = lo;
            if(hi < out->unsigned_upper_bound) out->unsigned_upper_bound = hi;
        }
		else {
			if(part.lower_bound > out->lower_bound) out->lower_bound = part.lower_bound;
			if(part.upper_bound < out->upper_bound) out->upper_bound = part.upper_bound;
		}
	}
	return (out->unsigned_bounds ? out->unsigned_lower_bound <= out->unsigned_upper_bound : out->lower_bound <= out->upper_bound) ? 0 : -1;
}
static int
extract_integer_use_range(asn1p_expr_t *expr,
		asn1typed_integer_value_range_t *out) {
	asn1typed_integer_value_range_t declared = {0}, effective = {0};
	int named = expr->expr_type == A1TC_REFERENCE;
	size_t i;
	if(!expr->constraints || extract_integer_value_range(expr->constraints, &declared)
		|| !declared.has_value_range) goto bad;
	if(!expr->combined_constraints) {
		*out = declared; return 0;
	}
	if(extract_effective_use_integer(expr->combined_constraints, &effective, named)
		|| !effective.has_value_range) goto bad;
	if(declared.unsigned_bounds || effective.unsigned_bounds) {
        uint64_t dlo, dhi, elo, ehi;
        if((!declared.unsigned_bounds && (declared.lower_bound < 0 || declared.is_extensible || declared.tail_count)) ||
           (!effective.unsigned_bounds && (effective.lower_bound < 0 || effective.is_extensible || effective.tail_count))) goto bad;
        dlo = declared.unsigned_bounds ? declared.unsigned_lower_bound : (uint64_t)declared.lower_bound;
        dhi = declared.unsigned_bounds ? declared.unsigned_upper_bound : (uint64_t)declared.upper_bound;
        elo = effective.unsigned_bounds ? effective.unsigned_lower_bound : (uint64_t)effective.lower_bound;
        ehi = effective.unsigned_bounds ? effective.unsigned_upper_bound : (uint64_t)effective.upper_bound;
        if(named ? (elo < dlo || ehi > dhi) : (elo != dlo || ehi != dhi)) goto bad;
        free(declared.tail); free(declared.extension_additions); *out = effective; return 0;
    }
	if(named) {
		if(declared.is_extensible || declared.tail || declared.tail_count ||
			effective.is_extensible || effective.tail || effective.tail_count ||
			effective.lower_bound < declared.lower_bound ||
			effective.upper_bound > declared.upper_bound) goto bad;
	} else {
		if(effective.lower_bound != declared.lower_bound || effective.upper_bound != declared.upper_bound ||
			effective.is_extensible != declared.is_extensible || effective.tail_count != declared.tail_count || effective.extension_addition_count != declared.extension_addition_count) goto bad;
        for(i = 0; i < declared.extension_addition_count; ++i)
            if(effective.extension_additions[i].lower_bound != declared.extension_additions[i].lower_bound || effective.extension_additions[i].upper_bound != declared.extension_additions[i].upper_bound) goto bad;
		for(i = 0; i < declared.tail_count; ++i)
			if(effective.tail[i].lower_bound != declared.tail[i].lower_bound ||
				effective.tail[i].upper_bound != declared.tail[i].upper_bound) goto bad;
	}
	free(declared.tail); free(declared.extension_additions); *out = effective; return 0;
bad:
	free(declared.tail); free(declared.extension_additions); free(effective.tail); free(effective.extension_additions); return -1;
}

static int
put_ref(asn1typed_type_ref_t *ref, asn1p_expr_t *expr) {
	asn1typed_primitive_kind_e primitive;
	if(!expr) return -1;
	primitive = primitive_from_name(reference_name(expr));
	if(primitive == ASN1TYPED_PRIMITIVE_INVALID)
		primitive = primitive_from_expr(expr);
	if(primitive != ASN1TYPED_PRIMITIVE_INVALID)
		return asn1typed_type_ref_init_primitive(ref, primitive);
	if(expr->expr_type == A1TC_REFERENCE) {
		asn1p_expr_t *target = referenced_type(expr);
		/* An alias declaration is a TYPEREF; its own identity is kept. */
		if(target && (target->meta_type == AMT_TYPE ||
			(target->meta_type == AMT_TYPEREF && !target->lhs_params &&
			 !target->rhs_pspecs && terminal_type(target))) && target->Identifier &&
			target->module && target->module->ModuleName)
			return asn1typed_type_ref_init(ref, target->module->ModuleName,
				target->Identifier);
	}
	return -1;
}

/* Ordinary references use the source module's explicit namespace: local
 * declarations, named IMPORTS, or a two-component module-qualified reference.
 * No global same-name fallback and no terminal ref_expr cache. This narrow
 * fixed-tree lookup avoids the legacy namespace allocator's unchecked OOM path.
 * OID-renamed imports and longer/object-class references remain unsupported. */
static asn1p_expr_t *named_declaration(asn1p_module_t *, const char *);
static asn1p_expr_t *
ordinary_reference_target(asn1p_t *tree, asn1p_expr_t *expr) {
    asn1p_module_t *source = NULL, *m;
    asn1p_expr_t *target = NULL;
    asn1p_xports_t *xp;
    const char *name;
    if(!expr || expr->expr_type != A1TC_REFERENCE) return NULL;
    if(!expr->reference || !expr->module ||
            !expr->reference->components || !expr->reference->comp_count ||
            expr->reference->comp_count > 2) return NULL;
    name = expr->reference->components[expr->reference->comp_count - 1].name;
    if(!name) return NULL;
    if(expr->reference->comp_count == 2) {
        const char *module = expr->reference->components[0].name;
        if(!module) return NULL;
        TQ_FOR(m, &tree->modules, mod_next)
            if(m->ModuleName && !strcmp(m->ModuleName, module)) { source = m; break; }
        target = source ? named_declaration(source, name) : NULL;
    } else {
        target = named_declaration(expr->module, name);
        if(!target) TQ_FOR(xp, &expr->module->imports, xp_next) {
            asn1p_expr_t *imported;
            TQ_FOR(imported, &xp->xp_members, next) {
                if(!imported->Identifier || strcmp(imported->Identifier, name)) continue;
                if(source || !xp->fromModuleName || xp->identifier.oid || xp->identifier.value) return NULL;
                TQ_FOR(m, &tree->modules, mod_next)
                    if(m->ModuleName && !strcmp(m->ModuleName, xp->fromModuleName)) { source = m; break; }
                if(!source) return NULL;
            }
        }
        if(!target && source) target = named_declaration(source, name);
    }
    if(!target || (target->meta_type != AMT_TYPE && target->meta_type != AMT_TYPEREF) ||
            !target->Identifier || !target->module || !target->module->ModuleName) return NULL;
    return target;
}

typedef struct ordinary_profile_s {
    asn1p_expr_t *generic;
    const asn1typed_type_ref_t *instance;
    asn1p_expr_t *fixed_choice; /* Borrowed only during extraction. */
} ordinary_profile_t;

/* Bind only ungoverned, named ordinary type arguments. The explicit namespace
 * identity is the key, not the fixer's spelling-based clone name. */
static int ordinary_formal(const ordinary_profile_t *p, asn1p_expr_t *e) {
    int i;
    const char *name = reference_name(e);
    if(!p || !p->generic || !name) return -1;
    for(i = 0; i < p->generic->lhs_params->params_count; ++i)
        if(!strcmp(name, p->generic->lhs_params->params[i].argument)) return i;
    return -1;
}
static int ordinary_template_valid(asn1p_expr_t *g, size_t count) {
    size_t i, j;
    if(!g || !g->lhs_params || g->rhs_pspecs || !g->lhs_params->params ||
            count != (size_t)g->lhs_params->params_count || !count || count > 64 ||
            g->expr_type == A1TC_REFERENCE || g->specializations.pspecs_count < 0 ||
            (g->specializations.pspecs_count && !g->specializations.pspec)) return 0;
    for(i = 0; i < count; ++i) {
        const char *a = g->lhs_params->params[i].argument;
        if(g->lhs_params->params[i].governor || !a || a[0] < 'A' || a[0] > 'Z') return 0;
        for(j = 0; j < i; ++j) if(!strcmp(a, g->lhs_params->params[j].argument)) return 0;
    }
    return 1;
}
/* Tags belong to an exact fixed specialization, never to its generated name.
 * Resolve actuals lexically: the fixer need not cache these references. This
 * matcher does not relax source-use reference cache validation below. */
static int ordinary_fixed_choice(asn1p_t *tree, ordinary_profile_t *p) {
    asn1p_expr_t *g = p->generic;
    int i;
    if(!g || g->expr_type != ASN_CONSTR_CHOICE) return 0;
    for(i = 0; i < g->specializations.pspecs_count; ++i) {
        asn1p_expr_t *rhs = g->specializations.pspec[i].rhs_pspecs;
        asn1p_expr_t *a, *clone, *source, *fixed;
        size_t n = 0;
        int equal = 1;
        if(!rhs) continue;
        TQ_FOR(a, &rhs->members, next) {
            asn1p_expr_t *target = ordinary_reference_target(tree, a);
            if(n >= p->instance->actual_count || !target || target->lhs_params ||
                    a->rhs_pspecs || a->constraints || a->combined_constraints ||
                    (a->reference->ref_expr && a->reference->ref_expr != target) ||
                    strcmp(target->module->ModuleName, p->instance->actuals[n].module) ||
                    strcmp(target->Identifier, p->instance->actuals[n].source_name)) {
                equal = 0; break;
            }
            ++n;
        }
        if(!equal || n != p->instance->actual_count) continue;
        clone = g->specializations.pspec[i].my_clone;
        if(p->fixed_choice || !clone || clone->module != g->module || clone->expr_type != ASN_CONSTR_CHOICE)
            return -1;
        /* Member names and extension partitions must still match the template.
         * Semantic types/constraints continue to come from the generic profile. */
        source = TQ_FIRST(&g->members); fixed = TQ_FIRST(&clone->members);
        for(; source && fixed; source = TQ_NEXT(source, next), fixed = TQ_NEXT(fixed, next)) {
            if((source->expr_type == A1TC_EXTENSIBLE) != (fixed->expr_type == A1TC_EXTENSIBLE)) return -1;
            if(source->expr_type == A1TC_EXTENSIBLE) continue;
            if(!source->Identifier || !fixed->Identifier || strcmp(source->Identifier, fixed->Identifier)) return -1;
            {
                int formal = ordinary_formal(p, source);
                if(formal >= 0) {
                    asn1p_expr_t *target = ordinary_reference_target(tree, fixed);
                    if(!target || (fixed->reference->ref_expr && fixed->reference->ref_expr != target) ||
                            strcmp(target->module->ModuleName, p->instance->actuals[formal].module) ||
                            strcmp(target->Identifier, p->instance->actuals[formal].source_name)) return -1;
                } else {
                    if(source->expr_type != fixed->expr_type || source->module != fixed->module) return -1;
                    if(source->expr_type == A1TC_REFERENCE) {
                        asn1p_expr_t *left = ordinary_reference_target(tree, source);
                        asn1p_expr_t *right = ordinary_reference_target(tree, fixed);
                        if(!left || left != right) return -1;
                        if(!source->rhs_pspecs) {
                            if((source->reference->ref_expr && source->reference->ref_expr != left) ||
                                    (fixed->reference->ref_expr && fixed->reference->ref_expr != right)) return -1;
                        } else {
                            asn1p_expr_t *sa, *fa;
                            if(!fixed->rhs_pspecs) return -1;
                            sa = TQ_FIRST(&source->rhs_pspecs->members);
                            fa = TQ_FIRST(&fixed->rhs_pspecs->members);
                            for(; sa && fa; sa = TQ_NEXT(sa, next), fa = TQ_NEXT(fa, next)) {
                                asn1p_expr_t *st, *ft = ordinary_reference_target(tree, fa);
                                int f = ordinary_formal(p, sa);
                                if(sa->rhs_pspecs || fa->rhs_pspecs || sa->constraints || fa->constraints ||
                                        sa->combined_constraints || fa->combined_constraints || !ft || ft->lhs_params ||
                                        (fa->reference->ref_expr && fa->reference->ref_expr != ft)) return -1;
                                if(f >= 0) {
                                    if(strcmp(ft->module->ModuleName, p->instance->actuals[f].module) ||
                                            strcmp(ft->Identifier, p->instance->actuals[f].source_name)) return -1;
                                } else {
                                    st = ordinary_reference_target(tree, sa);
                                    if(!st || st != ft || (sa->reference->ref_expr && sa->reference->ref_expr != st)) return -1;
                                }
                            }
                            if(sa || fa) return -1;
                        }
                    }
                }
            }
            if(source->tag.tag_class != TC_NOCLASS && fixed->tag.tag_class != TC_NOCLASS &&
                    (source->tag.tag_class != fixed->tag.tag_class || source->tag.tag_value != fixed->tag.tag_value)) return -1;
        }
        if(source || fixed) return -1;
        p->fixed_choice = clone;
    }
    return 0;
}

static char *ordinary_instance_key(const char *name, const asn1typed_type_actual_t *a, size_t n) {
    size_t i, bytes = strlen(name) + 8;
    char *key;
    for(i = 0; i < n; ++i) {
        size_t add = strlen(a[i].module) + strlen(a[i].source_name) + 2;
        if(bytes > SIZE_MAX - add) return NULL;
        bytes += add;
    }
    key = malloc(bytes);
    if(!key) return NULL;
    snprintf(key, bytes, "$type$%s", name);
    for(i = 0; i < n; ++i) {
        strcat(key, "$"); strcat(key, a[i].module); strcat(key, "$"); strcat(key, a[i].source_name);
    }
    return key;
}
static int ordinary_parameter_ref(asn1p_t *tree, asn1typed_type_ref_t *out,
        asn1p_expr_t *use, const ordinary_profile_t *p) {
    asn1p_expr_t *g = ordinary_reference_target(tree, use), *arg;
    asn1typed_type_actual_t actuals[64] = {{0}};
    size_t n = 0;
    char *key;
    int rc;
    if(!g || !use->rhs_pspecs) return -1;
    TQ_FOR(arg, &use->rhs_pspecs->members, next) {
        asn1p_expr_t *target;
        int formal;
        if(n == 64 || arg->expr_type != A1TC_REFERENCE || arg->rhs_pspecs ||
                arg->lhs_params || arg->constraints || arg->combined_constraints) return -1;
        formal = ordinary_formal(p, arg);
        if(formal >= 0) actuals[n] = p->instance->actuals[formal];
        else {
            target = ordinary_reference_target(tree, arg);
            if(!target || target->lhs_params || (arg->reference->ref_expr && arg->reference->ref_expr != target)) return -1;
            actuals[n].kind = ASN1TYPED_ACTUAL_TYPE_REFERENCE;
            actuals[n].module = target->module->ModuleName; actuals[n].source_name = target->Identifier;
        }
        ++n;
    }
    if(!ordinary_template_valid(g, n)) return -1;
    /* Fixed source uses must point to the exact declaration's specialization
     * with these actual namespace identities. Unfixed template-internal uses
     * may have no cache; substitution there is explicit in this profile. */
    if(!use->reference) return -1;
    if(use->reference->ref_expr) {
        int i, found = 0;
        for(i = 0; i < g->specializations.pspecs_count; ++i) {
            asn1p_expr_t *rhs, *a;
            size_t j = 0;
            int equal = 1;
            if(g->specializations.pspec[i].my_clone != use->reference->ref_expr) continue;
            rhs = g->specializations.pspec[i].rhs_pspecs;
            if(!rhs) return -1;
            TQ_FOR(a, &rhs->members, next) {
                asn1typed_type_actual_t actual = {0};
                asn1p_expr_t *target;
                int formal = ordinary_formal(p, a);
                if(j >= n || a->expr_type != A1TC_REFERENCE || a->rhs_pspecs || a->constraints || a->combined_constraints) { equal = 0; break; }
                if(formal >= 0) actual = p->instance->actuals[formal];
                else {
                    target = ordinary_reference_target(tree, a);
                    if(!target || target->lhs_params) { equal = 0; break; }
                    actual.module = target->module->ModuleName; actual.source_name = target->Identifier;
                }
                if(strcmp(actual.module, actuals[j].module) || strcmp(actual.source_name, actuals[j].source_name)) equal = 0;
                ++j;
            }
            if(equal && j == n) found = 1;
        }
        if(!found) return -1;
    } else if(!p->generic) return -1;
    key = ordinary_instance_key(g->Identifier, actuals, n);
    if(!key) return -1;
    rc = asn1typed_type_ref_init_parameterized(out, g->module->ModuleName, key, actuals, n);
    free(key); return rc;
}

static int
put_profile_ref(asn1p_t *tree, asn1typed_type_ref_t *ref,
        asn1p_expr_t *expr, const ordinary_profile_t *ordinary) {
    asn1p_expr_t *target;
    int formal;
    if(!ordinary || !expr || expr->expr_type != A1TC_REFERENCE) return put_ref(ref, expr);
    if(expr->rhs_pspecs) return ordinary_parameter_ref(tree, ref, expr, ordinary);
    formal = ordinary_formal(ordinary, expr);
    if(formal >= 0) return asn1typed_type_ref_init(ref,
        ordinary->instance->actuals[formal].module, ordinary->instance->actuals[formal].source_name);
    target = ordinary_reference_target(tree, expr);
    if(!target || target->lhs_params) return -1;
    return asn1typed_type_ref_init(ref, target->module->ModuleName, target->Identifier);
}

/* Anonymous constructed bodies receive collision-free owned source keys. '$'
 * cannot occur in an ASN.1 identifier; the path remains parser-independent. */
static int inline_constructed(const asn1p_expr_t *e) {
    return e && (e->expr_type == ASN_CONSTR_SEQUENCE ||
        e->expr_type == ASN_CONSTR_SEQUENCE_OF || e->expr_type == ASN_CONSTR_CHOICE);
}
static int inline_constructed_constraints_owned(const asn1p_expr_t *e) {
    return e && !e->rhs_pspecs && !e->lhs_params &&
        (e->expr_type == ASN_CONSTR_SEQUENCE_OF || (!e->constraints && !e->combined_constraints));
}
/* Constrained direct elements need their own primitive body: collection SIZE
 * belongs to the list, never to its element. Named use restrictions continue
 * through the existing rejection path. The primitive extractor validates the
 * complete effective constraint when this anonymous dependency is closed. */
static int inline_constrained_primitive_element(const asn1p_expr_t *e) {
    asn1typed_primitive_kind_e kind = primitive_from_expr(e);
    return e && !e->lhs_params && !e->rhs_pspecs &&
        (e->constraints || e->combined_constraints) &&
        (kind == ASN1TYPED_PRIMITIVE_INTEGER || kind == ASN1TYPED_PRIMITIVE_BIT_STRING);
}
static int put_inline_constructed_ref(asn1typed_type_ref_t *ref,
        const asn1typed_type_t *owner, const char *member) {
    const char *name = owner->identity.source_name;
    char *key;
    size_t n;
    int rc;
    if(!name || !owner->identity.module || !member) return -1;
    n = strlen(name) + strlen(member) + 10;
    key = malloc(n);
    if(!key) return -1;
    snprintf(key, n, "%s%s$%s", strncmp(name, "$inline$", 8) ? "$inline$" : "", name, member);
    rc = asn1typed_type_ref_init(ref, owner->identity.module, key);
    free(key);
    return rc;
}

static int put_parameterized_object_set_ref(asn1p_t *tree,
		asn1typed_type_ref_t *ref, asn1p_expr_t *use,
		char *error, size_t error_size);

/* A ::= Generic {{Set}} names one instance; a use of A is a use of it. */
static asn1p_expr_t *
parameterized_alias(asn1p_expr_t *use) {
	asn1p_expr_t *target = use->rhs_pspecs ? NULL : referenced_type(use);
	return target && target->meta_type == AMT_TYPEREF &&
		target->expr_type == A1TC_REFERENCE && target->rhs_pspecs &&
		!target->lhs_params && !target->constraints ? target : use;
}

static int
populate_enumerated_items(asn1typed_type_t *out, asn1p_expr_t *body,
		const char *file, char *error, size_t error_size,
		const char *owner_name) {
	asn1p_expr_t *member;
	int saw_extension_marker = 0;
	int saw_root_item = 0;
	if(!out || out->kind != ASN1TYPED_TYPE_ENUMERATED || !body ||
		body->expr_type != ASN_BASIC_ENUMERATED || body->rhs_pspecs ||
		body->constraints || body->combined_constraints) {
		set_error(error, error_size,
			"%s: unsupported inline ENUMERATED body", owner_name);
		return -1;
	}
	TQ_FOR(member, &body->members, next) {
		if(member->expr_type == A1TC_EXTENSIBLE) {
			if(saw_extension_marker || !saw_root_item) {
				set_error(error, error_size,
					"%s: unsupported ENUMERATED extension marker placement",
					owner_name);
				return -1;
			}
			saw_extension_marker = 1;
			out->is_extensible = 1;
			continue;
		}
		if(member->meta_type != AMT_VALUE ||
			member->expr_type != A1TC_UNIVERVAL || !member->Identifier ||
			!member->Identifier[0] ||
			asn1typed_type_add_enum_item_ex(out, member->Identifier,
				saw_extension_marker, file, member->_lineno)) {
			set_error(error, error_size, "%s: invalid ENUMERATED item",
				owner_name);
			return -1;
		}
		{
			size_t index = out->enum_item_count - 1;
			intmax_t number;
			if(!member->value || member->value->type != ATV_INTEGER)
				asn1typed_enum_item_set_numeric_unavailable(out, index);
			else if(constraint_bound(member->value, &number))
				asn1typed_enum_item_set_numeric_unsupported(out, index);
			else asn1typed_enum_item_set_numeric_evidence(out, index, number);
		}
		if(!saw_extension_marker) saw_root_item = 1;
	}
	if(!saw_root_item) {
		set_error(error, error_size, "%s: ENUMERATED requires a root item",
			owner_name);
		return -1;
	}
	{
		asn1typed_wire_finalize_result_e finalized =
			asn1typed_enumerated_evidence_finalize(out, error, error_size);
		if(finalized == ASN1TYPED_WIRE_FINALIZE_ERROR) return -1;
		if(finalized == ASN1TYPED_WIRE_FINALIZE_UNAVAILABLE && error && error_size)
			error[0] = 0;
	}
	return 0;
}

static int
add_field_profile_raw(asn1p_t *tree, asn1typed_type_t *type, asn1p_expr_t *field,
		const char *file, const char *module, char *error, size_t error_size, const ordinary_profile_t *ordinary) {
	asn1typed_presence_e presence;
	asn1typed_size_constraint_t field_size = {0};
	asn1typed_integer_value_range_t field_value_range = {0};
	int marker_flags;
	int owns_inline_size = 0;
	int owns_inline_integer_range = 0;
	int result;
	if(!field->Identifier) {
		set_error(error, error_size, "%s: unnamed SEQUENCE component at line %d",
			module, field->_lineno);
		return -1;
	}
	marker_flags = field->marker.flags;
	if(!ordinary && (marker_flags & EM_DEFAULT) == EM_DEFAULT) {
		set_error(error, error_size, "%s.%s: DEFAULT presence is unsupported",
			module, field->Identifier);
		return -1;
	}
	presence = ((marker_flags & EM_OPTIONAL) == EM_OPTIONAL ||
        (ordinary && (marker_flags & EM_DEFAULT) == EM_DEFAULT)) ?
		ASN1TYPED_PRESENCE_OPTIONAL : ASN1TYPED_PRESENCE_MANDATORY;
    if(inline_constructed(field)) {
        asn1typed_type_ref_t ref = {0};
        int rc;
        if(!inline_constructed_constraints_owned(field) || put_inline_constructed_ref(&ref, type, field->Identifier)) {
            set_error(error, error_size, "%s.%s: unsupported inline constructed constraints or allocation failure", module, field->Identifier); return -1;
        }
        rc = asn1typed_type_add_field_ref(type, field->Identifier, &ref, presence, file, field->_lineno);
        asn1typed_type_ref_clear(&ref);
        return rc;
    }
	if(field->constraints || (field->expr_type != A1TC_REFERENCE &&
		(primitive_accepts_exact_size(primitive_from_expr(field)) ||
		 primitive_from_expr(field) == ASN1TYPED_PRIMITIVE_INTEGER) && field->combined_constraints)) {
		asn1typed_primitive_kind_e primitive = primitive_from_expr(field);
		if(primitive == ASN1TYPED_PRIMITIVE_INVALID && field->expr_type == A1TC_REFERENCE)
			primitive = primitive_from_expr(terminal_type(field));
		if((field->meta_type != AMT_TYPE &&
			!(field->meta_type == AMT_TYPEREF && (primitive_accepts_exact_size(primitive) ||
			 primitive == ASN1TYPED_PRIMITIVE_INTEGER))) || field->rhs_pspecs ||
			primitive == ASN1TYPED_PRIMITIVE_INVALID) {
			if(reject_unowned_inline_constraint(field, module, field->Identifier,
					error, error_size)) return -1;
			return -1;
		}
		if(primitive == ASN1TYPED_PRIMITIVE_OCTET_STRING &&
			is_opaque_contents_constraint(field->constraints) &&
			(!field->combined_constraints ||
			 is_opaque_contents_constraint(field->combined_constraints))) {
			/* Existing OCTET STRING field ownership is sufficient. */
		} else if(primitive_accepts_exact_size(primitive)) {
			if(extract_octet_bit_use_size(field, &field_size)) {
				set_error(error, error_size, "%s.%s: inline constrained type is unsupported", module, field->Identifier);
				return -1;
			}
			owns_inline_size = 1;
		} else if(primitive == ASN1TYPED_PRIMITIVE_INTEGER) {
			if(extract_integer_use_range(field, &field_value_range)) {
				set_error(error, error_size,
					"%s.%s: unsupported inline INTEGER constraint", module,
					field->Identifier);
				return -1;
			}
			owns_inline_integer_range = 1;
		} else {
			if(extract_size_constraint(field->constraints, &field_size,
					primitive_accepts_exact_size(primitive))) {
				if(reject_unowned_inline_constraint(field, module, field->Identifier,
						error, error_size)) return -1;
				return -1;
			}
			owns_inline_size = 1;
		}
	}
	if(field->meta_type == AMT_TYPE &&
		field->expr_type == ASN_BASIC_ENUMERATED) {
		asn1typed_type_t body;
		memset(&body, 0, sizeof(body));
		body.kind = ASN1TYPED_TYPE_ENUMERATED;
		if(field->rhs_pspecs || populate_enumerated_items(&body, field, file,
				error, error_size, field->Identifier)) {
			asn1typed_type_clear(&body);
			return -1;
		}
		result = asn1typed_type_add_inline_enumerated_field(type,
			field->Identifier, &body, presence, file, field->_lineno);
		asn1typed_type_clear(&body);
		if(result) {
			set_error(error, error_size,
				"%s.%s: out of memory extracting inline ENUMERATED field",
				module, field->Identifier);
			return -1;
		}
		return 0;
	}
	{
		asn1typed_type_ref_t ref;
		memset(&ref, 0, sizeof(ref));
		if(!ordinary && field->rhs_pspecs ?
			put_parameterized_object_set_ref(tree, &ref, field,
				error, error_size) : put_profile_ref(tree, &ref, field, ordinary)) {
			if(field->rhs_pspecs) {
				free(field_value_range.tail); free(field_value_range.extension_additions);
				return -1;
			}
			set_error(error, error_size, "%s.%s: unsupported field type at line %d",
				module, field->Identifier, field->_lineno);
			free(field_value_range.tail); free(field_value_range.extension_additions);
			return -1;
		}
		if(field->rhs_pspecs) {
			result = asn1typed_type_add_field_ref(type, field->Identifier,
				&ref, presence, file, field->_lineno);
		} else if(ref.kind == ASN1TYPED_REF_PRIMITIVE) {
			result = asn1typed_type_add_primitive_field(type, field->Identifier,
				ref.primitive_kind, presence, file, field->_lineno);
		} else {
			result = asn1typed_type_add_field(type, field->Identifier,
				ref.module, ref.source_name, presence, file, field->_lineno);
		}
		asn1typed_type_ref_clear(&ref);
		if(!result && owns_inline_size)
			type->fields[type->field_count - 1].size_constraint = field_size;
		if(!result && owns_inline_integer_range) {
			type->fields[type->field_count - 1].value_range = field_value_range;
			field_value_range.tail = NULL; field_value_range.extension_additions = NULL;
		}
		if(result) {
			set_error(error, error_size, "%s.%s: out of memory extracting field",
				module, field->Identifier);
			free(field_value_range.tail); free(field_value_range.extension_additions);
			return -1;
		}
	}
	return 0;
}

static int ordinary_default(asn1p_expr_t *field, asn1typed_field_t *out, char *error, size_t size) {
    asn1p_expr_t *body = terminal_type(field), *item;
    asn1p_value_t *v = field->marker.default_value;
    asn1typed_default_value_t d = {0};
    if(!body || !v) goto bad;
    if(body->expr_type == ASN_BASIC_INTEGER) {
        asn1typed_integer_value_range_t r = {0};
        size_t i;
        int valid;
        if(constraint_bound(v, &d.number) || (field->constraints ? extract_integer_use_range(field, &r) :
            extract_integer_value_range(field->combined_constraints ? field->combined_constraints :
                (body->combined_constraints ? body->combined_constraints : body->constraints), &r))) goto bad;
        valid = !r.has_value_range || (!r.unsigned_bounds && d.number >= r.lower_bound && d.number <= r.upper_bound);
        for(i = 0; !valid && i < r.tail_count; ++i)
            valid = d.number >= r.tail[i].lower_bound && d.number <= r.tail[i].upper_bound;
        if(r.unsigned_bounds) valid = d.number >= 0 && (uintmax_t)d.number >= r.unsigned_lower_bound && (uintmax_t)d.number <= r.unsigned_upper_bound;
        free(r.tail); free(r.extension_additions);
        if(!valid) goto bad;
        d.kind = ASN1TYPED_DEFAULT_INTEGER;
    } else if(body->expr_type == ASN_BASIC_BOOLEAN && !field->constraints && !field->combined_constraints) {
        if(v->type != ATV_TRUE && v->type != ATV_FALSE) goto bad;
        d.kind = ASN1TYPED_DEFAULT_BOOLEAN; d.number = v->type == ATV_TRUE;
    } else if(body->expr_type == ASN_BASIC_ENUMERATED && !field->constraints && !field->combined_constraints) {
        const char *symbol = v->type == ATV_REFERENCED && v->value.reference &&
            v->value.reference->comp_count == 1 ? v->value.reference->components[0].name : NULL;
        int found = 0;
        TQ_FOR(item, &body->members, next) {
            intmax_t number;
            if(item->expr_type == A1TC_EXTENSIBLE || !item->Identifier || constraint_bound(item->value, &number)) continue;
            if((symbol && !strcmp(symbol, item->Identifier)) || (v->type == ATV_INTEGER && !constraint_bound(v, &d.number) && d.number == number)) {
                if(found++) goto bad;
                d.number = number; d.enum_symbol = item->Identifier;
            }
        }
        if(!found) goto bad;
        d.kind = ASN1TYPED_DEFAULT_ENUMERATED;
    } else goto bad;
    if(asn1typed_default_value_copy(&out->default_value, &d)) goto bad;
    out->presence = ASN1TYPED_PRESENCE_DEFAULT; return 0;
bad:
    set_error(error, size, "%s: unsupported or invalid DEFAULT scalar", field->Identifier); return -1;
}
static int add_field_profile(asn1p_t *tree, asn1typed_type_t *type, asn1p_expr_t *field,
        const char *file, const char *module, char *error, size_t size, const ordinary_profile_t *ordinary) {
    if(add_field_profile_raw(tree, type, field, file, module, error, size, ordinary)) return -1;
    if(ordinary && (field->marker.flags & EM_DEFAULT) == EM_DEFAULT)
        return ordinary_default(field, &type->fields[type->field_count - 1], error, size);
    if(ordinary && field->marker.default_value) {
        set_error(error, size, "%s: DEFAULT value without DEFAULT marker", field->Identifier); return -1;
    }
    return 0;
}

static int
populate_type_profile(asn1p_t *tree, asn1typed_type_t *out, asn1p_expr_t *decl,
		const char *file, char *error, size_t error_size, const ordinary_profile_t *ordinary) {
	asn1p_expr_t *body = terminal_type(decl);
	asn1p_expr_t *member;
	if(!body) {
		set_error(error, error_size, "%s: unresolved or cyclic type reference",
			decl->Identifier);
		return -1;
	}
    /* Alias declaration location remains owned on out; inherited members and
     * enum items belong to the terminal body's source file. */
    if(ordinary && body->module && body->module->source_file_name) {
        file = body->module->source_file_name;
    }
	switch(out->kind) {
	case ASN1TYPED_TYPE_PRIMITIVE: {
		asn1typed_primitive_kind_e primitive = primitive_from_expr(body);
		asn1typed_size_constraint_t size_constraint = {0};
		asn1typed_integer_value_range_t value_range = {0};
		const asn1p_constraint_t *constraint = decl->combined_constraints ?
			decl->combined_constraints : decl->constraints;
		if(primitive == ASN1TYPED_PRIMITIVE_INVALID)
			primitive = primitive_from_name(reference_name(body));
		if(asn1typed_type_set_primitive(out, primitive)) {
			set_error(error, error_size, "%s: unsupported primitive type",
				decl->Identifier);
			return -1;
		}
		/* ContentsConstraint qualifies only the carrier bytes. Do not follow
		 * its payload reference, including self-contained RRC response types.
		 * Both declared and effective trees must be exact; mixed SIZE/value
		 * clauses must never disappear through this compatibility path. */
		if(primitive == ASN1TYPED_PRIMITIVE_OCTET_STRING) {
			int opaque = opaque_contents_declaration(decl, body);
			if(opaque < 0) {
				set_error(error, error_size, "%s: unsupported opaque primitive constraint", decl->Identifier);
				return -1;
			}
			if(opaque) return 0;
		}
		if((primitive == ASN1TYPED_PRIMITIVE_INTEGER ?
			extract_integer_value_range(constraint, &value_range) :
			extract_size_constraint(constraint, &size_constraint,
				primitive_accepts_exact_size(primitive)))) {
			set_error(error, error_size,
				"%s: unsupported or unrepresentable primitive constraint",
				decl->Identifier);
			return -1;
		}
		out->size_constraint = size_constraint;
		out->value_range = value_range;
		return 0;
	}
	case ASN1TYPED_TYPE_SEQUENCE: {
        int extended = 0;
        size_t roots = 0, additions = 0;
        TQ_FOR(member, &body->members, next) {
            asn1typed_field_t *field;
            if(member->expr_type == A1TC_EXTENSIBLE) {
                if(extended) { set_error(error, error_size, "%s: multiple SEQUENCE extension markers are unsupported", decl->Identifier); return -1; }
                extended = out->is_extensible = 1;
                continue;
            }
            if(extended && !ordinary) { set_error(error, error_size, "%s: SEQUENCE component after extension marker is unsupported", decl->Identifier); return -1; }
            if(member->is_extension_addition_group) {
                asn1typed_type_ref_t ref = {0};
                char key[64];
                if(!ordinary || !extended) { set_error(error, error_size, "%s: extension addition group outside additions", decl->Identifier); return -1; }
                snprintf(key, sizeof(key), "@group%zu", additions);
                if(put_inline_constructed_ref(&ref, out, key) ||
                   asn1typed_type_add_field_ref(out, key, &ref, ASN1TYPED_PRESENCE_OPTIONAL, file, member->_lineno)) {
                    asn1typed_type_ref_clear(&ref); return -1;
                }
                asn1typed_type_ref_clear(&ref);
            } else if(add_field_profile(tree, out, member, file, decl->module->ModuleName, error, error_size, ordinary)) return -1;
            field = &out->fields[out->field_count - 1];
            if(ordinary) {
                field->component_role = !extended ? ASN1TYPED_COMPONENT_ROOT :
                    member->is_extension_addition_group ? ASN1TYPED_COMPONENT_GROUP : ASN1TYPED_COMPONENT_ADDITION;
            }
            if(extended) ++additions; else ++roots;
        }
        if(ordinary) {
            out->ordinary_structure_owned = 1;
            out->ordinary_root_count = roots; out->ordinary_addition_count = additions;
            out->unknown_extension_policy = extended ? ASN1TYPED_UNKNOWN_SEQUENCE_SKIP : ASN1TYPED_UNKNOWN_EXTENSION_NONE;
            if(asn1typed_ordinary_extension_structure_finalize(out, error, error_size) != ASN1TYPED_WIRE_FINALIZE_OK) return -1;
        }
        /* Retain the old root-only evidence for legacy renderers. */
        if(extended && !additions &&
           (asn1typed_sequence_set_extension_structure(out, roots, 0) ||
            asn1typed_sequence_extension_structure_finalize(out, error, error_size) != ASN1TYPED_WIRE_FINALIZE_OK)) return -1;
        /* Legacy setter invalidates ordinary evidence, so finalize it last. */
        if(ordinary && asn1typed_ordinary_extension_structure_finalize(out, error, error_size) != ASN1TYPED_WIRE_FINALIZE_OK) return -1;
        return 0;
    }
	case ASN1TYPED_TYPE_SEQUENCE_OF:
		{
			asn1typed_size_constraint_t size_constraint = {0};
			const asn1p_constraint_t *constraint = decl->combined_constraints ?
				decl->combined_constraints : decl->constraints;
			if(extract_size_constraint(constraint, &size_constraint, 1) ||
				(size_constraint.has_size_constraint && size_constraint.lower_bound < 0)) {
				set_error(error, error_size,
					"%s: unsupported or unrepresentable SEQUENCE OF SIZE constraint",
					decl->Identifier);
				return -1;
			}
			out->size_constraint = size_constraint;
		}
		member = TQ_FIRST(&body->members);
		if(!member || TQ_NEXT(member, next)) {
			set_error(error, error_size, "%s: malformed SEQUENCE OF element",
				decl->Identifier);
			return -1;
		}
        {
            asn1typed_type_ref_t ref = {0};
            int rc;
            if(inline_constructed(member)) {
                if(!inline_constructed_constraints_owned(member)) { set_error(error, error_size, "%s: unsupported inline constructed element constraints", decl->Identifier); return -1; }
                rc = put_inline_constructed_ref(&ref, out, "@element");
            } else if(inline_constrained_primitive_element(member)) {
                rc = put_inline_constructed_ref(&ref, out, "@element");
            } else if(ordinary && member->expr_type == ASN_BASIC_ENUMERATED &&
                    !member->lhs_params && !member->rhs_pspecs) {
                /* Anonymous enum list elements need an owned declaration, just
                 * like inline structures. Existing enum extraction validates
                 * labels, extensions and constraints when closing this path. */
                rc = put_inline_constructed_ref(&ref, out, "@element");
            } else if(!ordinary && member->rhs_pspecs) {
                rc = put_parameterized_object_set_ref(tree, &ref, member, error, error_size);
            } else {
                if(reject_unowned_inline_constraint(member, decl->module->ModuleName,
                        decl->Identifier, error, error_size)) return -1;
                rc = put_profile_ref(tree, &ref, member, ordinary);
            }
            if(rc) { if(error && error_size && !error[0]) set_error(error, error_size, "%s: unsupported collection reference or allocation failure", decl->Identifier); return -1; }
            /* Transfer the complete reference, including object-set actuals. */
            asn1typed_type_ref_clear(&out->element_type);
            out->element_type = ref;
        }
		return 0;
	case ASN1TYPED_TYPE_ENUMERATED:
		return populate_enumerated_items(out, body, file, error, error_size,
			decl->Identifier);
	case ASN1TYPED_TYPE_CHOICE:
		{
			asn1typed_wire_finalize_result_e finalize_result;
            int extended = 0;
            TQ_FOR(member, &body->members, next) {
                if(member->expr_type == A1TC_EXTENSIBLE) {
                    if(extended) {
                        set_error(error, error_size, "%s: second CHOICE extension marker is unsupported", decl->Identifier); return -1;
                    }
                    extended = out->is_extensible = 1;
                } else if(extended) ++out->ordinary_addition_count;
                else ++out->ordinary_root_count;
            }
            if(!out->ordinary_root_count) {
                set_error(error, error_size, "%s: CHOICE requires a root alternative", decl->Identifier); return -1;
            }
            if(!ordinary) {
                out->choice_addition_count = out->ordinary_addition_count;
                out->ordinary_root_count = out->ordinary_addition_count = 0;
            }
            if(out->is_extensible && !out->ordinary_addition_count) out->choice_root_only_extension_owned = 1;
            extended = 0;
		TQ_FOR(member, &body->members, next) {
			asn1typed_type_ref_t ref;
			asn1typed_size_constraint_t alternative_size = {0};
			asn1typed_integer_value_range_t alternative_value_range = {0};
			const asn1typed_size_constraint_t *size_ptr = NULL;
			const asn1typed_integer_value_range_t *value_range_ptr = NULL;
            if(member->expr_type == A1TC_EXTENSIBLE) { extended = 1; continue; }
			if(!member->Identifier) {
				set_error(error, error_size,
					"%s: unnamed CHOICE alternative at line %d",
					decl->Identifier, member->_lineno);
				return -1;
			}
			if(!inline_constructed(member) && (member->constraints || (member->expr_type != A1TC_REFERENCE &&
				(primitive_accepts_exact_size(primitive_from_expr(member)) ||
				 primitive_from_expr(member) == ASN1TYPED_PRIMITIVE_INTEGER) && member->combined_constraints))) {
				asn1typed_primitive_kind_e primitive = primitive_from_expr(member);
				if(primitive == ASN1TYPED_PRIMITIVE_INVALID && member->expr_type == A1TC_REFERENCE)
					primitive = primitive_from_expr(terminal_type(member));
				if((member->meta_type != AMT_TYPE &&
					!(member->meta_type == AMT_TYPEREF && (primitive_accepts_exact_size(primitive) ||
					 primitive == ASN1TYPED_PRIMITIVE_INTEGER))) || member->rhs_pspecs ||
					primitive == ASN1TYPED_PRIMITIVE_INVALID) {
					if(reject_unowned_inline_constraint(member, decl->Identifier,
							member->Identifier, error, error_size)) return -1;
					return -1;
				}
				if(primitive == ASN1TYPED_PRIMITIVE_OCTET_STRING &&
					is_opaque_contents_constraint(member->constraints) &&
					(!member->combined_constraints ||
					 is_opaque_contents_constraint(member->combined_constraints))) {
					/* Same opaque ownership boundary as SEQUENCE fields. */
				} else if(primitive_accepts_exact_size(primitive)) {
					if(extract_octet_bit_use_size(member, &alternative_size)) {
						set_error(error, error_size, "%s.%s: inline constrained type is unsupported", decl->Identifier, member->Identifier);
						return -1;
					}
					size_ptr = &alternative_size;
				} else if(primitive == ASN1TYPED_PRIMITIVE_INTEGER) {
					if(extract_integer_use_range(member, &alternative_value_range)) {
						set_error(error, error_size, "%s.%s: unsupported inline INTEGER constraint", decl->Identifier, member->Identifier);
						return -1;
					}
					value_range_ptr = &alternative_value_range;
				} else {
					if(extract_size_constraint(member->constraints,
							&alternative_size,
							primitive_accepts_exact_size(primitive))) {
						if(reject_unowned_inline_constraint(member,
								decl->Identifier, member->Identifier,
								error, error_size)) return -1;
						return -1;
					}
					size_ptr = &alternative_size;
				}
			}
			memset(&ref, 0, sizeof(ref));
            if(inline_constructed(member) && !inline_constructed_constraints_owned(member)) { set_error(error, error_size, "%s.%s: unsupported inline constructed constraints", decl->Identifier, member->Identifier); return -1; }
            if(member->meta_type == AMT_TYPE && member->expr_type == ASN_BASIC_ENUMERATED) {
                asn1typed_type_t enum_body = {0}; int rc;
                enum_body.kind = ASN1TYPED_TYPE_ENUMERATED;
                if(member->rhs_pspecs || populate_enumerated_items(&enum_body, member, file,
                       error, error_size, member->Identifier)) { asn1typed_type_clear(&enum_body); return -1; }
                rc = asn1typed_type_add_inline_enumerated_alternative(out, member->Identifier, &enum_body, file, (unsigned)member->_lineno);
                asn1typed_type_clear(&enum_body);
                if(rc) { set_error(error, error_size, "%s.%s: could not store inline ENUMERATED alternative", decl->Identifier, member->Identifier); return -1; }
            } else {
			if(inline_constructed(member) ? put_inline_constructed_ref(&ref, out, member->Identifier) :
                (!ordinary && parameterized_alias(member)->rhs_pspecs ? put_parameterized_object_set_ref(tree, &ref,
                    parameterized_alias(member), error, error_size) : put_profile_ref(tree, &ref, member, ordinary))) {
				if(!ordinary && parameterized_alias(member)->rhs_pspecs) {
					free(alternative_value_range.tail); free(alternative_value_range.extension_additions);
					return -1;
				}
				set_error(error, error_size,
					"%s.%s: unsupported or unresolved CHOICE alternative type at line %d",
					decl->Identifier, member->Identifier, member->_lineno);
				free(alternative_value_range.tail); free(alternative_value_range.extension_additions);
				return -1;
			}
			if(asn1typed_type_add_choice_alternative(out, member->Identifier,
					&ref, size_ptr, value_range_ptr, file, member->_lineno)) {
				asn1typed_type_ref_clear(&ref);
				free(alternative_value_range.tail); free(alternative_value_range.extension_additions);
				set_error(error, error_size,
					"%s.%s: could not store CHOICE alternative",
					decl->Identifier, member->Identifier);
				return -1;
			}
            }
			{
				size_t alternative_index = out->alternative_count - 1;
                if(ordinary) out->alternatives[alternative_index].is_extension_addition = extended;
				asn1p_expr_t *tag_member = member;
                if(ordinary && ordinary->fixed_choice && member->tag.tag_class == TC_NOCLASS) {
                    asn1p_expr_t *fixed;
                    TQ_FOR(fixed, &ordinary->fixed_choice->members, next)
                        if(fixed->Identifier && !strcmp(fixed->Identifier, member->Identifier)) { tag_member = fixed; break; }
                }
                asn1typed_tag_class_e tag_class =
                    owned_tag_class(tag_member->tag.tag_class);
				if(tag_class != ASN1TYPED_TAG_CLASS_UNKNOWN &&
					tag_member->tag.tag_value >= 0 &&
					tag_member->tag.tag_value <= INTMAX_MAX) {
					if(asn1typed_choice_alternative_set_wire_evidence(
						out, alternative_index, tag_class,
						(intmax_t)tag_member->tag.tag_value)) {
						asn1typed_type_ref_clear(&ref);
						free(alternative_value_range.tail); free(alternative_value_range.extension_additions);
						set_error(error, error_size,
							"%s.%s: could not store CHOICE tag evidence",
							decl->Identifier, member->Identifier);
						return -1;
					}
				} else if(tag_member->tag.tag_class != TC_NOCLASS) {
					asn1typed_choice_alternative_set_wire_unsupported(out,
						alternative_index);
				}
			}
			asn1typed_type_ref_clear(&ref);
			free(alternative_value_range.tail); free(alternative_value_range.extension_additions);
		}
		if(!out->alternative_count) {
			set_error(error, error_size, "%s: empty CHOICE is unsupported",
				decl->Identifier);
			return -1;
		}
        if(ordinary) {
            out->ordinary_structure_owned = 1;
            out->unknown_extension_policy = out->is_extensible ? ASN1TYPED_UNKNOWN_CHOICE_PRESERVE_OPAQUE : ASN1TYPED_UNKNOWN_EXTENSION_NONE;
            finalize_result = asn1typed_ordinary_extension_structure_finalize(out, error, error_size);
        } else finalize_result = asn1typed_choice_wire_evidence_finalize(out, error, error_size);
		if(finalize_result == ASN1TYPED_WIRE_FINALIZE_ERROR) {
			if(!error || !error_size || !error[0])
				set_error(error, error_size,
					"%s: internal CHOICE wire evidence finalization failure",
					decl->Identifier);
			return -1;
		}
		if(finalize_result == ASN1TYPED_WIRE_FINALIZE_UNAVAILABLE &&
			error && error_size) error[0] = '\0';
		}
		return 0;
	default:
		set_error(error, error_size, "%s: unsupported ASN.1 type", decl->Identifier);
		return -1;
	}
}

static int
add_field(asn1p_t *tree, asn1typed_type_t *type, asn1p_expr_t *field,
        const char *file, const char *module, char *error, size_t size) {
    return add_field_profile(tree, type, field, file, module, error, size, 0);
}
static int
populate_type(asn1p_t *tree, asn1typed_type_t *out, asn1p_expr_t *decl,
        const char *file, char *error, size_t size) {
    return populate_type_profile(tree, out, decl, file, error, size, 0);
}

static int close_inline_dependencies(asn1p_t *, asn1typed_module_t *, char *, size_t);

int
asn1typed_extract_module(asn1p_t *tree, const char *module_name,
		asn1typed_module_t *out, char *error, size_t error_size) {
	asn1p_module_t *source, *mod;
	asn1p_expr_t *decl;
	const char *file;
	unsigned first_line = 1;
	if(error && error_size) error[0] = '\0';
	if(!tree || !module_name || !out) {
		set_error(error, error_size, "invalid extractor arguments");
		return -1;
	}
	memset(out, 0, sizeof(*out));
	source = NULL;
	TQ_FOR(mod, &tree->modules, mod_next) {
		if(mod->ModuleName && !strcmp(mod->ModuleName, module_name)) {
			source = mod;
			break;
		}
	}
	if(!source) {
		set_error(error, error_size, "ASN.1 module '%s' not found", module_name);
		return -1;
	}
	file = source->source_file_name ? source->source_file_name : "<unknown>";
	decl = TQ_FIRST(&source->members);
	if(decl) first_line = decl->_lineno > 0 ? (unsigned)decl->_lineno : 1;
	if(asn1typed_module_init(out, source->ModuleName, file, first_line)) {
		set_error(error, error_size, "%s: out of memory creating IR module", module_name);
		return -1;
	}
	out->tag_default = module_tag_default(source);
	TQ_FOR(decl, &source->members, next) {
		asn1typed_type_kind_e kind;
		asn1typed_type_t *type;
		if(decl->meta_type != AMT_TYPE || !decl->Identifier) continue;
		kind = kind_of_type(terminal_type(decl));
		if(kind == (asn1typed_type_kind_e)-1) {
			set_error(error, error_size, "%s: unsupported ASN.1 construct at line %d",
				decl->Identifier, decl->_lineno);
			goto fail;
		}
		/* Complete this type before adding another: add_type may realloc types. */
		if(asn1typed_module_add_type(out, decl->Identifier, kind, file,
				decl->_lineno > 0 ? (unsigned)decl->_lineno : 0, &type)) {
			set_error(error, error_size, "%s: out of memory adding IR type",
				decl->Identifier);
			goto fail;
		}
		if(populate_type(tree, type, decl, file, error, error_size)) goto fail;
	}
	if(close_inline_dependencies(tree, out, error, error_size)) goto fail;
	return 0;
fail:
	asn1typed_module_clear(out);
	return -1;
}

/* IOC settings and actual parameters are not all dereferenced by the fixer.
 * Resolve those through its namespace rules, never a global name scan. */
static asn1p_expr_t *
ioc_resolve(asn1p_t *tree, asn1p_expr_t *context, asn1p_ref_t *ref) {
	asn1_namespace_t *ns;
	asn1p_expr_t *result;
	asn1p_ref_t lookup;
	if(!context || !context->module || !ref || !ref->comp_count ||
		!ref->components) return NULL;
	if(ref->ref_expr) return ref->ref_expr;
	ns = asn1_namespace_new_from_module(context->module, 1);
	if(!ns) return NULL;
	lookup = *ref;
	result = asn1f_lookup_symbol_ex(tree, ns, context, &lookup);
	asn1_namespace_free(ns);
	return result;
}

static asn1p_expr_t *
named_declaration(asn1p_module_t *module, const char *name) {
	asn1p_expr_t *decl;
	TQ_FOR(decl, &module->members, next)
		if(decl->Identifier && !strcmp(decl->Identifier, name)) return decl;
	return NULL;
}

/* Resolve an anonymous path without modifying the frozen Parser/Fixer tree. */
static asn1p_expr_t *inline_declaration(asn1p_module_t *module, const char *name) {
    asn1p_expr_t *node = NULL, *member;
    char *part;
    char *path, *token;
    if(strncmp(name, "$inline$", 8)) return NULL;
    path = strdup(name + 8);
    if(!path) return NULL;
    part = path;
    while(part && *part) {
        char *next;
        token = part;
        next = strchr(token, '$');
        if(next) *next++ = 0;
        if(!node) node = named_declaration(module, token);
        else {
            asn1p_expr_t *body = terminal_type(node);
            node = NULL;
            if(body) {
                if(!strcmp(token, "@element") && body->expr_type == ASN_CONSTR_SEQUENCE_OF)
                    node = TQ_FIRST(&body->members);
                else if(!strncmp(token, "@group", 6)) {
                    size_t ordinal = 0; int extended = 0;
                    char expected[64];
                    TQ_FOR(member, &body->members, next) {
                        if(member->expr_type == A1TC_EXTENSIBLE) { extended = 1; continue; }
                        if(!extended) continue;
                        snprintf(expected, sizeof(expected), "@group%zu", ordinal++);
                        if(member->is_extension_addition_group && !strcmp(token, expected)) { node = member; break; }
                    }
                } else TQ_FOR(member, &body->members, next)
                    if(member->Identifier && !strcmp(member->Identifier, token)) { node = member; break; }
            }
        }
        if(!node) break;
        part = next;
    }
    free(path);
    return node;
}

/* The fixed parameter and table-constraint representations both contain a
 * reference to the actual object set, sometimes wrapped as a value set. */
static asn1p_ref_t *
ioc_set_reference(asn1p_value_t *value) {
	asn1p_constraint_t *ct;
	if(!value) return NULL;
	if(value->type == ATV_REFERENCED) return value->value.reference;
	if(value->type == ATV_TYPE) {
		asn1p_expr_t *expr = value->value.v_type;
		return expr && expr->expr_type == A1TC_REFERENCE ? expr->reference : NULL;
	}
	if(value->type != ATV_VALUESET) return NULL;
	ct = value->value.constraint;
	if(!ct || ct->type != ACT_EL_TYPE) return NULL;
	value = ct->containedSubtype;
	if(!value) return NULL;
	if(value->type == ATV_REFERENCED) return value->value.reference;
	if(value->type == ATV_TYPE) {
		asn1p_expr_t *expr = value->value.v_type;
		return expr && expr->expr_type == A1TC_REFERENCE ? expr->reference : NULL;
	}
	return NULL;
}

static asn1p_expr_t *
ioc_actual_set(asn1p_t *tree, asn1p_expr_t *expr) {
	asn1p_expr_t *parameter, *set;
	asn1p_constraint_t *ct;
	if(!expr || !expr->rhs_pspecs) return NULL;
	parameter = TQ_FIRST(&expr->rhs_pspecs->members);
	if(!parameter || TQ_NEXT(parameter, next)) return NULL;
	ct = parameter->constraints;
	if(!ct || ct->type != ACT_EL_TYPE) return NULL;
	set = ioc_resolve(tree, parameter, ioc_set_reference(ct->containedSubtype));
	return set && set->meta_type == AMT_VALUESET ? set : NULL;
}

static int
simple_object_set_setting(asn1p_value_t *value) {
	if(!value) return 0;
	if(value->type == ATV_VALUESET) {
		asn1p_constraint_t *ct = value->value.constraint;
		if(!ct || ct->type != ACT_EL_TYPE || !ct->containedSubtype) return 0;
		value = ct->containedSubtype;
	}
	if(value->type == ATV_REFERENCED) return value->value.reference != NULL;
	if(value->type == ATV_TYPE) {
		asn1p_expr_t *expr = value->value.v_type;
		return expr && expr->expr_type == A1TC_REFERENCE && expr->reference &&
			!expr->rhs_pspecs;
	}
	return 0;
}

/* Normalize the single B7a object-set actual carried by one parameter. The
 * returned strings and expression are borrowed from the fixed tree. */
static int
object_set_actual(asn1p_t *tree, asn1p_expr_t *parameter,
		asn1typed_type_actual_t *actual, asn1p_expr_t **set_out) {
	asn1p_ref_t *ref;
	asn1p_expr_t *set;
	if(set_out) *set_out = NULL;
	if(!tree || !parameter || !actual || !parameter->constraints ||
		parameter->constraints->type != ACT_EL_TYPE ||
		!simple_object_set_setting(parameter->constraints->containedSubtype))
		return -1;
	ref = ioc_set_reference(parameter->constraints->containedSubtype);
	if(!ref || ref->comp_count != 1 || !ref->components ||
		!ref->components[0].name || !*ref->components[0].name) return -1;
	set = ioc_resolve(tree, parameter, ref);
	if(!set || set->meta_type != AMT_VALUESET || !set->Identifier ||
		!set->Identifier[0] || !set->module || !set->module->ModuleName ||
		!set->module->ModuleName[0]) return -1;
	actual->kind = ASN1TYPED_ACTUAL_OBJECT_SET_REFERENCE;
	actual->module = set->module->ModuleName;
	actual->source_name = set->Identifier;
	if(set_out) *set_out = set;
	return 0;
}

static int
class_field_governor_matches(asn1p_t *tree, asn1p_expr_t *generic,
		size_t parameter_index, asn1p_expr_t *set) {
	asn1p_expr_t *class_expr;
	if(!generic || !generic->lhs_params ||
		parameter_index >= (size_t)generic->lhs_params->params_count ||
		!generic->lhs_params->params[parameter_index].governor || !set ||
		!set->reference) return 0;
	class_expr = ioc_resolve(tree, generic,
		generic->lhs_params->params[parameter_index].governor);
	return class_expr && class_expr->expr_type == A1TC_CLASSDEF &&
		ioc_resolve(tree, set, set->reference) == class_expr;
}

/* Recover the original generic declaration through its specialization table.
 * Clone metadata is deliberately not copied into the owned reference. */
static asn1p_expr_t *
generic_for_specialization(asn1p_t *tree, asn1p_expr_t *specialization) {
	asn1p_module_t *module;
	asn1p_expr_t *decl;
	if(!tree || !specialization) return NULL;
	TQ_FOR(module, &tree->modules, mod_next) {
		TQ_FOR(decl, &module->members, next) {
			int i;
			if(!decl->lhs_params || !decl->Identifier || !decl->module) continue;
			for(i = 0; i < decl->specializations.pspecs_count; ++i)
				if(decl->specializations.pspec[i].my_clone == specialization)
					return decl;
		}
	}
	return NULL;
}

static int
put_parameterized_object_set_ref(asn1p_t *tree, asn1typed_type_ref_t *ref,
		asn1p_expr_t *use, char *error, size_t error_size) {
	asn1p_expr_t *specialization, *generic, *formal_class, *actual_set;
	asn1p_expr_t *parameter;
	asn1typed_type_actual_t actual;
	if(!tree || !ref || !use || !use->rhs_pspecs || !use->reference ||
		use->reference->comp_count != 1 || !use->reference->components ||
		!use->reference->components[0].name || !*use->reference->components[0].name) {
		set_error(error, error_size, "%s.%s: malformed parameterized type reference",
			use && use->parent_expr && use->parent_expr->Identifier ?
				use->parent_expr->Identifier : "CHOICE",
			use && use->Identifier ? use->Identifier : "<unnamed>");
		return -1;
	}
	specialization = ioc_resolve(tree, use, use->reference);
	generic = generic_for_specialization(tree, specialization);
	if(!generic || generic->lhs_params->params_count != 1 ||
		!generic->lhs_params->params[0].governor ||
		!generic->lhs_params->params[0].governor->comp_count) {
		set_error(error, error_size, "%s.%s: unsupported parameterized target/formal",
			generic && generic->Identifier ? generic->Identifier :
				use->reference->components[0].name,
			use->Identifier ? use->Identifier : "<unnamed>");
		return -1;
	}
	formal_class = ioc_resolve(tree, generic,
		generic->lhs_params->params[0].governor);
	parameter = TQ_FIRST(&use->rhs_pspecs->members);
	if(!parameter || TQ_NEXT(parameter, next) || !parameter->constraints ||
		parameter->constraints->type != ACT_EL_TYPE ||
		!simple_object_set_setting(parameter->constraints->containedSubtype)) {
		set_error(error, error_size, "%s.%s: unsupported actual parameter representation",
			generic->Identifier, use->Identifier ? use->Identifier : "<unnamed>");
		return -1;
	}
	if(object_set_actual(tree, parameter, &actual, &actual_set)) {
		set_error(error, error_size, "%s.%s: unresolved or non-object-set actual '%s'",
			generic->Identifier, use->Identifier ? use->Identifier : "<unnamed>",
			parameter->Identifier ? parameter->Identifier : "<unnamed>");
		return -1;
	}
	if(!formal_class || formal_class->expr_type != A1TC_CLASSDEF ||
		!class_field_governor_matches(tree, generic, 0, actual_set)) {
		set_error(error, error_size, "%s.%s: object-set actual is incompatible with formal",
			generic->Identifier, use->Identifier ? use->Identifier : "<unnamed>");
		return -1;
	}
	if(asn1typed_type_ref_init_parameterized(ref, generic->module->ModuleName,
			generic->Identifier, &actual, 1)) {
		set_error(error, error_size, "%s.%s: out of memory storing parameterized reference",
			generic->Identifier, use->Identifier ? use->Identifier : "<unnamed>");
		return -1;
	}
	return 0;
}

/* Accept exactly the bounded table/component relation, not an arbitrary
 * constraint containing a suitable-looking descendant. */
static const asn1p_constraint_t *
ioc_relation(asn1p_expr_t *component) {
	const asn1p_constraint_t *ct = component->constraints;
	if(ct && ct->type == ACT_CA_SET && ct->el_count == 1 && ct->elements)
		ct = ct->elements[0];
	return ct && ct->type == ACT_CA_CRC && ct->elements ? ct : NULL;
}

static int
validate_ioc_element(asn1p_t *tree, asn1p_expr_t *container, asn1p_expr_t *set) {
	asn1p_expr_t *element = TQ_FIRST(&container->members), *body, *member;
	asn1p_expr_t *class_expr, *id = NULL;
	const asn1p_constraint_t *criticality_ct = NULL, *value_ct = NULL;
	unsigned seen = 0;
	if(!element || TQ_NEXT(element, next) || element->expr_type != A1TC_REFERENCE ||
		ioc_actual_set(tree, element) != set) return -1;
	body = terminal_type(ioc_resolve(tree, element, element->reference));
	if(!body || body->expr_type != ASN_CONSTR_SEQUENCE) return -1;
	class_expr = ioc_resolve(tree, set, set->reference);
	if(!class_expr || class_expr->expr_type != A1TC_CLASSDEF) return -1;
	TQ_FOR(member, &body->members, next) {
		asn1p_ref_t prefix, *ref = member->reference;
		const asn1p_constraint_t *ct = ioc_relation(member), *setting;
		const char *name;
		unsigned bit;
		if(member->expr_type != A1TC_REFERENCE || member->marker.flags != EM_NOMARK ||
			!ref || ref->comp_count != 2 || !ref->components ||
			!ref->components[0].name || !(name = ref->components[1].name)) return -1;
		if(!strcmp(name, "&id")) bit = 1;
		else if(!strcmp(name, "&criticality")) bit = 2;
		else if(!strcmp(name, "&Value")) bit = 4;
		else return -1;
		if(seen & bit) return -1;
		seen |= bit;
		prefix = *ref;
		prefix.comp_count = 1;
		prefix.ref_expr = NULL; /* Full reference denotes the field, not its class. */
		if(ioc_resolve(tree, member, &prefix) != class_expr || !ct ||
			(bit == 1 ? ct->el_count != 1u :
			 bit == 2 ? (ct->el_count < 1u || ct->el_count > 2u) :
			 ct->el_count != 2u)) return -1;
		setting = ct->elements[0];
		if(!setting || setting->type != ACT_EL_VALUE || setting->el_count ||
			ioc_resolve(tree, member, ioc_set_reference(setting->value)) != set) return -1;
		if(bit == 1) id = member;
		if(bit == 2) criticality_ct = ct;
		if(bit == 4) value_ct = ct;
	}
	if(seen != 7 || !id || !id->Identifier || !criticality_ct || !value_ct) return -1;
	{
		const asn1p_constraint_t *relations[2];
		size_t relation_count = 0;
		size_t i;
		if(criticality_ct->el_count == 2) {
			if(!criticality_ct->elements[1]) return -1;
			relations[relation_count++] = criticality_ct->elements[1];
		}
		if(!value_ct->elements[1]) return -1;
		relations[relation_count++] = value_ct->elements[1];
		for(i = 0; i < relation_count; ++i) {
			const asn1p_constraint_t *at = relations[i];
			asn1p_ref_t *ref;
			const char *path;
			if(at->type != ACT_EL_VALUE || at->el_count || !at->value ||
				at->value->type != ATV_REFERENCED) return -1;
			ref = at->value->value.reference;
			if(!ref || ref->comp_count != 1 || !ref->components ||
				!(path = ref->components[0].name) || path[0] != '@' ||
				strcmp(path + 1, id->Identifier)) return -1;
		}
	}
	return 0;
}

/* One mandatory parameterized SEQUENCE OF whose element uses the same set
 * for its class fields and selects &Value through its &id component. */
static asn1p_expr_t *
message_object_set(asn1p_t *tree, asn1p_expr_t *message) {
	asn1p_expr_t *body = terminal_type(message);
	asn1p_expr_t *field, *marker, *container, *set;
	if(!body || body->expr_type != ASN_CONSTR_SEQUENCE) return NULL;
	field = TQ_FIRST(&body->members);
	if(!field || field->marker.flags != EM_NOMARK ||
		field->expr_type != A1TC_REFERENCE || !field->rhs_pspecs) return NULL;
	/* An extension marker carries no payload and does not change which
	 * parameterized field supplies the object-set association. Keep the shape
	 * bounded to one trailing marker; other sequence members remain invalid. */
	marker = TQ_NEXT(field, next);
	if(marker && (marker->expr_type != A1TC_EXTENSIBLE ||
		TQ_NEXT(marker, next))) return NULL;
	container = terminal_type(ioc_resolve(tree, field, field->reference));
	if(!container || container->expr_type != ASN_CONSTR_SEQUENCE_OF) return NULL;
	set = ioc_actual_set(tree, field);
	if(!set || validate_ioc_element(tree, container, set)) return NULL;
	return set;
}

/* The semantically identified IOC &criticality setting retains its source
 * identity when fixing resolves an enum reference to an integer. */
static const char *
ioc_criticality_identity(asn1p_expr_t *setting) {
	asn1p_ref_t *ref;
	size_t i;
	if(!setting || setting->meta_type != AMT_VALUE || !setting->Identifier ||
		!*setting->Identifier || !setting->value) return NULL;
	if(setting->value->type == ATV_INTEGER) return setting->Identifier;
	if(setting->value->type != ATV_REFERENCED) return NULL;
	ref = setting->value->value.reference;
	if(!ref || !ref->components || !ref->comp_count || ref->comp_count > 2)
		return NULL;
	for(i = 0; i < ref->comp_count; ++i)
		if(!ref->components[i].name || !*ref->components[i].name) return NULL;
	if(strcmp(ref->components[ref->comp_count - 1].name, setting->Identifier))
		return NULL;
	return setting->Identifier;
}

/* IOC &presence keeps its semantic identity in Identifier after fixing may
 * replace the source reference with its resolved integer value. */
static const char *
ioc_presence_identity(asn1p_expr_t *setting) {
	asn1p_ref_t *ref;
	size_t i;
	if(!setting || setting->meta_type != AMT_VALUE || !setting->Identifier ||
		!*setting->Identifier || !setting->value) return NULL;
	if(setting->value->type == ATV_INTEGER) return setting->Identifier;
	if(setting->value->type != ATV_REFERENCED) return NULL;
	ref = setting->value->value.reference;
	if(!ref || !ref->components || !ref->comp_count || ref->comp_count > 2)
		return NULL;
	for(i = 0; i < ref->comp_count; ++i)
		if(!ref->components[i].name || !*ref->components[i].name) return NULL;
	if(strcmp(ref->components[ref->comp_count - 1].name, setting->Identifier))
		return NULL;
	return setting->Identifier;
}

/* An IOC &id setting carries its source name independently of its value:
 * fixing may replace ATV_REFERENCED with the resolved ATV_INTEGER in place. */
static int
ioc_id_identity(asn1p_t *tree, asn1p_expr_t *setting,
		const char **symbol, int *has_numeric_id, intmax_t *numeric_id) {
	asn1p_ref_t *ref;
	asn1p_expr_t *resolved;
	asn1c_integer_t integer;
	size_t i;
	if(!setting || setting->meta_type != AMT_VALUE || !setting->Identifier ||
		!*setting->Identifier || !setting->value) return -1;
	*symbol = setting->Identifier;
	*has_numeric_id = 0;
	*numeric_id = 0;
	if(setting->value->type == ATV_INTEGER) {
		integer = setting->value->value.v_integer;
	} else if(setting->value->type == ATV_REFERENCED) {
		ref = setting->value->value.reference;
		if(!ref || !ref->components || !ref->comp_count || ref->comp_count > 2)
			return -1;
		for(i = 0; i < ref->comp_count; ++i)
			if(!ref->components[i].name || !*ref->components[i].name) return -1;
		if(strcmp(ref->components[ref->comp_count - 1].name,
				setting->Identifier)) return -1;
		resolved = ioc_resolve(tree, setting, ref);
		if(!resolved || resolved->meta_type != AMT_VALUE || !resolved->value ||
			resolved->value->type != ATV_INTEGER) return -1;
		integer = resolved->value->value.v_integer;
	} else {
		return -1;
	}
	if(integer >= INTMAX_MIN && integer <= INTMAX_MAX) {
		*has_numeric_id = 1;
		*numeric_id = (intmax_t)integer;
	}
	return 0;
}

static int
ioc_columns(asn1p_ioc_row_t *row, asn1p_expr_t **cells) {
	static const char *const names[] = { "id", "Value", "presence", "criticality" };
	size_t i, j;
	if(!row || !row->columns || !row->column) return -1;
	for(i = 0; i < row->columns; ++i) {
		const char *name;
		if(!row->column[i].field || !(name = row->column[i].field->Identifier))
			return -1;
		if(*name == '&') ++name;
		for(j = 0; j < 4; ++j) {
			if(strcmp(name, names[j])) continue;
			if(cells[j] || !row->column[i].value) return -1;
			cells[j] = row->column[i].value;
			break;
		}
	}
	return cells[0] && cells[1] && cells[2] && cells[3] ? 0 : -1;
}

static int
extract_ioc_row(asn1p_t *tree, asn1typed_type_t *message,
		asn1p_ioc_row_t *row, const char *file, char *error, size_t error_size) {
	asn1p_expr_t *cells[4] = { NULL, NULL, NULL, NULL };
	asn1p_expr_t value;
	asn1p_ref_t reference;
	asn1typed_type_ref_t ref;
	asn1typed_presence_e presence;
	asn1typed_criticality_e criticality;
	const char *symbol, *name, *p, *c;
	size_t i;
	int rc, has_numeric_id;
	intmax_t numeric_id = 0;
	if(ioc_columns(row, cells)) {
		set_error(error, error_size, "malformed IOC row: required id/Value/presence/criticality cell missing or duplicated");
		return -1;
	}
	if(ioc_id_identity(tree, cells[0], &symbol, &has_numeric_id, &numeric_id))
		goto bad_id;
	/* Retain T3 source_name compatibility; naming owns the IOC convention. */
	name = asn1typed_name_ioc_identity(symbol);
	if(!*name) goto bad_id;
	for(i = 0; i < message->field_count; ++i) {
		if(!strcmp(message->fields[i].source_name, name)) {
			set_error(error, error_size, "duplicate IOC semantic field identity '%s'", name);
			return -1;
		}
	}
	p = ioc_presence_identity(cells[2]);
	if(p && !strcmp(p, "mandatory")) presence = ASN1TYPED_PRESENCE_MANDATORY;
	else if(p && !strcmp(p, "optional")) presence = ASN1TYPED_PRESENCE_OPTIONAL;
	else if(p && !strcmp(p, "conditional")) presence = ASN1TYPED_PRESENCE_CONDITIONAL;
	else {
		set_error(error, error_size, "unrecognized IOC presence");
		return -1;
	}
	c = ioc_criticality_identity(cells[3]);
	if(c && !strcmp(c, "reject")) criticality = ASN1TYPED_CRITICALITY_REJECT;
	else if(c && !strcmp(c, "ignore")) criticality = ASN1TYPED_CRITICALITY_IGNORE;
	else if(c && !strcmp(c, "notify")) criticality = ASN1TYPED_CRITICALITY_NOTIFY;
	else {
		set_error(error, error_size, "unrecognized IOC criticality");
		return -1;
	}
	value = *cells[1];
	if(value.meta_type != AMT_TYPE && value.meta_type != AMT_TYPEREF) {
		set_error(error, error_size, "malformed IOC Value: expected a type setting");
		return -1;
	}
	if(value.expr_type == A1TC_REFERENCE && value.reference) {
		reference = *value.reference;
		reference.ref_expr = ioc_resolve(tree, cells[1], value.reference);
		value.reference = &reference;
	}
	memset(&ref, 0, sizeof(ref));
	if(kind_of_type(terminal_type(&value)) == (asn1typed_type_kind_e)-1 ||
		put_ref(&ref, &value)) {
		set_error(error, error_size, "unresolved or unsupported IOC Value type");
		return -1;
	}
	if(ref.kind == ASN1TYPED_REF_PRIMITIVE)
		rc = asn1typed_type_add_primitive_field(message, name, ref.primitive_kind,
			presence, file, cells[1]->_lineno > 0 ? (unsigned)cells[1]->_lineno : 0);
	else
		rc = asn1typed_type_add_field(message, name, ref.module, ref.source_name,
			presence, file, cells[1]->_lineno > 0 ? (unsigned)cells[1]->_lineno : 0);
	asn1typed_type_ref_clear(&ref);
	if(rc || asn1typed_field_set_ioc(&message->fields[message->field_count - 1],
			symbol, criticality, has_numeric_id, numeric_id)) {
		set_error(error, error_size, "out of memory storing IOC field");
		return -1;
	}
	return 0;
bad_id:
	set_error(error, error_size, "missing or invalid symbolic IOC id");
	return -1;
}

static int
actual_equal(const asn1typed_type_actual_t *left,
		const asn1typed_type_actual_t *right) {
	return left->kind == right->kind && left->module && right->module &&
		left->source_name && right->source_name &&
		!strcmp(left->module, right->module) &&
		!strcmp(left->source_name, right->source_name);
}

/* Resolve a durable instance key to exactly one specialization in that
 * generic's own table. Candidate identities are normalized through the same
 * namespace-based object-set resolver used by B7a references. */
static int
find_instance_specialization(asn1p_t *tree,
		const asn1typed_type_ref_t *identity, asn1p_expr_t **generic_out,
		asn1p_expr_t **specialization_out, char *error, size_t error_size) {
	asn1p_module_t *module = NULL;
	asn1p_expr_t *generic, *candidate;
	size_t i, matches = 0;
	if(generic_out) *generic_out = NULL;
	if(specialization_out) *specialization_out = NULL;
	if(!tree || !identity || identity->kind != ASN1TYPED_REF_NAMED ||
		!identity->module || !identity->source_name ||
		!identity->actual_count || !identity->actuals) {
		set_error(error, error_size, "invalid bound-instance semantic identity");
		return -1;
	}
	TQ_FOR(module, &tree->modules, mod_next)
		if(module->ModuleName && !strcmp(module->ModuleName, identity->module)) break;
	if(!module || !module->ModuleName) {
		set_error(error, error_size, "bound-instance generic module '%s' not found",
			identity->module);
		return -1;
	}
	generic = named_declaration(module, identity->source_name);
	if(!generic) {
		set_error(error, error_size,
			"bound-instance generic declaration '%s.%s' not found",
			identity->module, identity->source_name);
		return -1;
	}
	if(!generic->lhs_params || !generic->lhs_params->params) {
		set_error(error, error_size,
			"bound-instance generic '%s.%s' has unsupported parameter form",
			identity->module, identity->source_name);
		return -1;
	}
	if((size_t)generic->lhs_params->params_count != identity->actual_count) {
		set_error(error, error_size,
			"bound-instance generic '%s.%s' formal/actual count mismatch (%d/%lu)",
			identity->module, identity->source_name,
			generic->lhs_params->params_count,
			(unsigned long)identity->actual_count);
		return -1;
	}
	if(generic->specializations.pspecs_count < 0 ||
		(generic->specializations.pspecs_count &&
		 !generic->specializations.pspec)) {
		set_error(error, error_size,
			"%s.%s: malformed specialization table",
			identity->module, identity->source_name);
		return -1;
	}
	for(i = 0; i < (size_t)generic->specializations.pspecs_count; ++i) {
		asn1p_expr_t *rhs, *parameter, *clone;
		asn1typed_type_actual_t *actuals;
		size_t n = 0, j;
		int equal = 1;
		if(!(rhs = generic->specializations.pspec[i].rhs_pspecs) ||
			!(clone = generic->specializations.pspec[i].my_clone)) {
			set_error(error, error_size,
				"%s.%s: malformed specialization candidate",
				identity->module, identity->source_name);
			return -1;
		}
		actuals = (asn1typed_type_actual_t *)calloc(identity->actual_count,
			sizeof(*actuals));
		if(!actuals) {
			set_error(error, error_size, "out of memory matching bound specialization");
			return -1;
		}
		TQ_FOR(parameter, &rhs->members, next) {
			asn1p_expr_t *set = NULL;
			if(n >= identity->actual_count ||
				object_set_actual(tree, parameter, &actuals[n], &set) ||
				!class_field_governor_matches(tree, generic, n, set)) {
				free(actuals);
				set_error(error, error_size,
					"%s.%s: malformed or unsupported specialization actual",
					identity->module, identity->source_name);
				return -1;
			}
			++n;
		}
		if(n != identity->actual_count) {
			free(actuals);
			set_error(error, error_size,
				"%s.%s: specialization actual count mismatch",
				identity->module, identity->source_name);
			return -1;
		}
		for(j = 0; j < n; ++j)
			if(!actual_equal(&actuals[j], &identity->actuals[j])) equal = 0;
		free(actuals);
		if(equal) {
			++matches;
			candidate = clone;
		}
	}
	if(matches != 1) {
		set_error(error, error_size,
			"%s.%s: expected one semantic specialization match, found %lu",
			identity->module, identity->source_name, (unsigned long)matches);
		return -1;
	}
	if(generic_out) *generic_out = generic;
	if(specialization_out) *specialization_out = candidate;
	return 0;
}

static int
resolve_relation_actual(asn1p_t *tree, asn1p_expr_t *generic,
		asn1p_expr_t *field, const asn1typed_type_ref_t *identity,
		const asn1p_constraint_t *relation, size_t *index_out) {
	const asn1p_constraint_t *binding;
	asn1p_ref_t *ref;
	asn1p_expr_t *set = NULL;
	asn1typed_type_actual_t actual;
	size_t i, match_count = 0, match = 0;
	if(!tree || !generic || !field || !identity || !relation ||
		!relation->elements || relation->el_count < 1 || !index_out) return -1;
	binding = relation->elements[0];
	if(!binding || binding->type != ACT_EL_VALUE || binding->el_count ||
		!binding->value) return -1;
	ref = ioc_set_reference(binding->value);
	if(!ref || ref->comp_count != 1 || !ref->components ||
		!ref->components[0].name || !*ref->components[0].name) return -1;
	set = ioc_resolve(tree, field, ref);
	if(set && set->meta_type == AMT_VALUESET && set->Identifier && set->module &&
		set->module->ModuleName) {
		actual.kind = ASN1TYPED_ACTUAL_OBJECT_SET_REFERENCE;
		actual.module = set->module->ModuleName;
		actual.source_name = set->Identifier;
	} else {
		/* A specialized constraint may retain the formal parameter name.
		 * Resolve that name through the matching generic's ordered formals and
		 * the already-validated instance actuals. */
		for(i = 0; i < (size_t)generic->lhs_params->params_count; ++i) {
			const char *formal = generic->lhs_params->params[i].argument;
			if(formal && !strcmp(formal, ref->components[0].name)) break;
		}
		if(i >= identity->actual_count) return -1;
		actual = identity->actuals[i];
	}
	if(actual.kind != ASN1TYPED_ACTUAL_OBJECT_SET_REFERENCE) return -1;
	for(i = 0; i < identity->actual_count; ++i)
		if(actual_equal(&actual, &identity->actuals[i])) {
			match = i;
			++match_count;
		}
	if(match_count != 1 || match >= identity->actual_count) return -1;
	*index_out = match;
	return 0;
}

static char *
component_selector(const asn1p_constraint_t *relation) {
	const asn1p_constraint_t *component;
	asn1p_ref_t *ref;
	char *name;
	if(!relation || relation->el_count != 2 || !relation->elements ||
		!(component = relation->elements[1]) || component->type != ACT_EL_VALUE ||
		component->el_count || !component->value ||
		component->value->type != ATV_REFERENCED) return NULL;
	ref = component->value->value.reference;
	if(!ref || ref->comp_count != 1 || !ref->components ||
		!(name = ref->components[0].name) || name[0] != '@' || !name[1])
		return NULL;
	return name + 1;
}

/* The empty-private contract is recognized by actual type semantics, never by
 * a class or fixture name. The selector is a non-UNIQUE tagged CHOICE. */
static int private_class_key(const asn1p_expr_t *field) {
    asn1p_expr_t *key, *a, *b;
    asn1typed_integer_value_range_t range = {0};
    int ok;
    if(!field || field->unique || field->expr_type != A1TC_CLASSFIELD_FTVFS) return 0;
    key = terminal_type(TQ_FIRST(&field->members));
    if(!key || key->expr_type != ASN_CONSTR_CHOICE || !(a = TQ_FIRST(&key->members)) || !(b = TQ_NEXT(a, next)) || TQ_NEXT(b, next)) return 0;
    if(primitive_from_expr(terminal_type(a)) != ASN1TYPED_PRIMITIVE_INTEGER || primitive_from_expr(terminal_type(b)) != ASN1TYPED_PRIMITIVE_OBJECT_IDENTIFIER) return 0;
    ok = !extract_integer_value_range(a->combined_constraints ? a->combined_constraints : a->constraints, &range) && range.has_value_range && !range.is_extensible && !range.tail_count && range.lower_bound == 0 && range.upper_bound == 65535;
    free(range.tail); free(range.extension_additions);
    return ok;
}

static int
materialize_class_field(asn1p_t *tree, asn1p_expr_t *generic,
		const asn1typed_type_ref_t *identity, asn1typed_type_t *body,
		asn1p_expr_t *member, const char *file, unsigned line,
		char *error, size_t error_size) {
	asn1p_ref_t prefix;
	asn1p_expr_t *class_expr, *class_field, *class_member;
	const asn1p_constraint_t *relation;
	char *field_component, *field_identity, *selector = NULL;
	asn1typed_class_field_relation_t owned_relation;
	asn1typed_type_ref_t fixed_ref;
	asn1typed_presence_e presence;
	size_t actual_index;
	int found = 0, rc = -1;
	memset(&owned_relation, 0, sizeof(owned_relation));
	memset(&fixed_ref, 0, sizeof(fixed_ref));
	if(!member->Identifier || !member->reference ||
		member->reference->comp_count != 2 || !member->reference->components ||
		!member->reference->components[0].name ||
		!member->reference->components[1].name ||
		member->reference->components[1].name[0] != '&') goto malformed;
	field_component = member->reference->components[1].name;
	field_identity = field_component + 1;
	if(!*field_identity) goto malformed;
	prefix = *member->reference;
	prefix.comp_count = 1;
	prefix.ref_expr = NULL;
	class_expr = ioc_resolve(tree, member, &prefix);
	if(!class_expr || class_expr->expr_type != A1TC_CLASSDEF ||
		!class_expr->Identifier || !class_expr->module ||
		!class_expr->module->ModuleName) goto malformed;
	TQ_FOR(class_member, &class_expr->members, next)
		if(class_member->Identifier &&
			!strcmp(class_member->Identifier, field_component)) {
			class_field = class_member;
			found = 1;
			break;
		}
	if(!found || class_field->meta_type != AMT_OBJECTFIELD) goto malformed;
	relation = ioc_relation(member);
	if(!relation || relation->el_count < 1 || relation->el_count > 2 ||
		resolve_relation_actual(tree, generic, member, identity, relation,
			&actual_index) || actual_index >= identity->actual_count) goto malformed;
	if(relation->el_count == 2) {
		selector = component_selector(relation);
		if(!selector) goto malformed;
	}
	if((member->marker.flags & EM_DEFAULT) == EM_DEFAULT) goto malformed;
	presence = (member->marker.flags & EM_OPTIONAL) == EM_OPTIONAL ?
		ASN1TYPED_PRESENCE_OPTIONAL : ASN1TYPED_PRESENCE_MANDATORY;
	if(class_field->expr_type == A1TC_CLASSFIELD_FTVFS) {
		asn1p_expr_t *fixed_type = TQ_FIRST(&class_field->members);
		if(!fixed_type || TQ_NEXT(fixed_type, next) || put_ref(&fixed_ref, fixed_type))
			goto malformed;
		if(selector) {
			owned_relation.class_module = class_expr->module->ModuleName;
			owned_relation.class_source_name = class_expr->Identifier;
			owned_relation.class_field_source_name = field_identity;
			owned_relation.actual_index = actual_index;
			owned_relation.has_selector = 1;
			owned_relation.selector_source_name = selector;
			rc = asn1typed_type_add_class_field(body, member->Identifier,
				ASN1TYPED_FIELD_FIXED_TYPE, &fixed_ref, &owned_relation,
			presence, file, line);
		} else {
			/* The studied fixed-type/no-selector shape is the UNIQUE class
			 * field. Keep its ordinary type without relation metadata. */
			if(!class_field->unique && !private_class_key(class_field)) goto malformed;
			rc = fixed_ref.kind == ASN1TYPED_REF_PRIMITIVE ?
				asn1typed_type_add_primitive_field(body, member->Identifier,
					fixed_ref.primitive_kind, presence, file, line) :
				asn1typed_type_add_field_ref(body, member->Identifier,
					&fixed_ref, presence, file, line);
		}
	} else if(class_field->expr_type == A1TC_CLASSFIELD_TFS && selector) {
		owned_relation.class_module = class_expr->module->ModuleName;
		owned_relation.class_source_name = class_expr->Identifier;
		owned_relation.class_field_source_name = field_identity;
		owned_relation.actual_index = actual_index;
		owned_relation.has_selector = 1;
		owned_relation.selector_source_name = selector;
		rc = asn1typed_type_add_class_field(body, member->Identifier,
			ASN1TYPED_FIELD_CLASS_FIELD_SELECTED_TYPE, NULL, &owned_relation,
		presence, file, line);
	} else {
		goto malformed;
	}
	asn1typed_type_ref_clear(&fixed_ref);
	if(rc) {
		set_error(error, error_size, "%s.%s: could not own specialized class field",
			generic->Identifier, member->Identifier);
		return -1;
	}
	return 0;
malformed:
	asn1typed_type_ref_clear(&fixed_ref);
	set_error(error, error_size,
		"%s.%s: malformed or unsupported specialized class-field reference",
		generic && generic->Identifier ? generic->Identifier : "<generic>",
		member && member->Identifier ? member->Identifier : "<unnamed>");
	return -1;
}

static int
materialize_bound_sequence_of(asn1p_t *tree, asn1p_expr_t *generic,
		const asn1typed_type_ref_t *identity, asn1p_expr_t *resolved,
		asn1typed_type_t *body, char *error, size_t error_size) {
	asn1p_expr_t *element = TQ_FIRST(&resolved->members);
	if(!element || TQ_NEXT(element, next) ||
		element->expr_type != A1TC_REFERENCE || !element->rhs_pspecs ||
		!element->reference || element->reference->comp_count != 1 ||
		!element->reference->components ||
		!element->reference->components[0].name ||
		!element->reference->components[0].name[0]) {
		set_error(error, error_size,
			"%s.%s: unsupported specialized SEQUENCE OF element",
			identity->module, identity->source_name);
		return -1;
	}
	body->kind = ASN1TYPED_TYPE_SEQUENCE_OF;
	if(extract_bound_body_size_constraint(tree, generic, resolved->constraints,
			&body->size_constraint)) {
		set_error(error, error_size,
			"%s.%s: unsupported specialized SEQUENCE OF SIZE constraint",
			identity->module, identity->source_name);
		return -1;
	}
	if(put_parameterized_object_set_ref(tree, &body->element_type, element,
			error, error_size)) return -1;
	if(body->element_type.kind != ASN1TYPED_REF_NAMED ||
		body->element_type.actual_count != 1 || !body->element_type.actuals ||
		body->element_type.actuals[0].kind !=
			ASN1TYPED_ACTUAL_OBJECT_SET_REFERENCE) {
		set_error(error, error_size,
			"%s.%s: specialized SEQUENCE OF element lost its parameterized actual",
			identity->module, identity->source_name);
		return -1;
	}
	return 0;
}

static int
materialize_bound_instance(asn1p_t *tree, asn1typed_module_t *out,
		size_t instance_index, char *error, size_t error_size) {
	const asn1typed_type_ref_t *identity;
	asn1typed_type_t body;
	asn1p_expr_t *generic, *specialization, *resolved, *member;
	int saw_extension = 0;
	size_t physical_roots = 0;
	int one_to_one = 1;
	if(!tree || !out || instance_index >= out->bound_instance_count) return -1;
	identity = &out->bound_instances[instance_index].identity;
	if(out->bound_instances[instance_index].body_materialized) return 0;
	if(find_instance_specialization(tree, identity, &generic, &specialization,
			error, error_size)) return -1;
	resolved = terminal_type(specialization);
	if(!resolved) {
		set_error(error, error_size,
			"%s.%s: specialization body is not a supported SEQUENCE",
			identity->module, identity->source_name);
		return -1;
	}
	memset(&body, 0, sizeof(body));
	if(resolved->expr_type == ASN_CONSTR_SEQUENCE_OF) {
		if(materialize_bound_sequence_of(tree, generic, identity, resolved,
				&body, error, error_size)) goto fail;
		if(asn1typed_bound_instance_set_body(out, instance_index, &body)) {
			set_error(error, error_size,
				"%s.%s: could not atomically own specialized SEQUENCE OF body",
				identity->module, identity->source_name);
			goto fail;
		}
		return 0;
	}
	if(resolved->expr_type != ASN_CONSTR_SEQUENCE) {
		set_error(error, error_size,
			"%s.%s: specialization body is not a supported SEQUENCE",
			identity->module, identity->source_name);
		return -1;
	}
	body.kind = ASN1TYPED_TYPE_SEQUENCE;
	TQ_FOR(member, &resolved->members, next) {
		const char *member_file = member->_lineno > 0 &&
			generic->module->source_file_name ?
			generic->module->source_file_name : "<unknown>";
		unsigned member_line = member->_lineno > 0 ?
			(unsigned)member->_lineno : 0;
		size_t before = body.field_count;
		if(member->expr_type == A1TC_EXTENSIBLE) {
			if(saw_extension) goto malformed_body;
			saw_extension = 1;
			body.is_extensible = 1;
			continue;
		}
		if(saw_extension || !member->Identifier || !member->Identifier[0])
			goto malformed_body;
		if(member->reference && member->reference->components &&
			member->reference->comp_count == 2 &&
			member->reference->components[1].name &&
			member->reference->components[1].name[0] == '&') {
			if(materialize_class_field(tree, generic, identity, &body, member,
					member_file, member_line, error, error_size)) goto fail;
		} else if(member->meta_type == AMT_TYPE &&
				member->expr_type == ASN_BASIC_ENUMERATED) {
			if(add_field(tree, &body, member, member_file,
					generic->module->ModuleName, error, error_size)) goto fail;
		} else {
			asn1typed_type_ref_t ref;
			asn1typed_presence_e presence;
			int rc;
			memset(&ref, 0, sizeof(ref));
			if(member->rhs_pspecs || put_ref(&ref, member)) {
				asn1typed_type_ref_clear(&ref);
				goto malformed_body;
			}
			if((member->marker.flags & EM_DEFAULT) == EM_DEFAULT) {
				asn1typed_type_ref_clear(&ref);
				goto malformed_body;
			}
			presence = (member->marker.flags & EM_OPTIONAL) == EM_OPTIONAL ?
				ASN1TYPED_PRESENCE_OPTIONAL : ASN1TYPED_PRESENCE_MANDATORY;
			rc = ref.kind == ASN1TYPED_REF_PRIMITIVE ?
				asn1typed_type_add_primitive_field(&body, member->Identifier,
					ref.primitive_kind, presence, member_file, member_line) :
				asn1typed_type_add_field_ref(&body, member->Identifier,
					&ref, presence, member_file, member_line);
			asn1typed_type_ref_clear(&ref);
			if(rc) goto malformed_body;
		}
		if(body.field_count <= before || body.field_count - before != 1 || physical_roots == SIZE_MAX)
			one_to_one = 0;
		else ++physical_roots;
	}
	if(saw_extension) {
		if(!one_to_one) asn1typed_sequence_set_extension_unsupported(&body);
		else if(asn1typed_sequence_set_extension_structure(&body, physical_roots, 0) ||
			asn1typed_sequence_extension_structure_finalize(&body, error, error_size) != ASN1TYPED_WIRE_FINALIZE_OK) goto fail;
	}
	if(!body.field_count || asn1typed_bound_instance_set_body(out,
			instance_index, &body)) goto malformed_body;
	return 0;
malformed_body:
	set_error(error, error_size, "%s.%s: malformed or unsupported specialized SEQUENCE body",
		identity->module, identity->source_name);
fail:
	asn1typed_type_clear(&body);
	return -1;
}

/* Add each reachable ordinary declaration once. The outer worklist handles
 * recursion without retaining a types-array pointer across reallocations. */
static int
inline_enum_field_identity_free(const asn1typed_field_t *field) {
	return field && field->type_semantics ==
		ASN1TYPED_FIELD_INLINE_ENUMERATED && field->inline_enumerated &&
		field->inline_enumerated->kind == ASN1TYPED_TYPE_ENUMERATED &&
		field->inline_enumerated->enum_item_count &&
		field->inline_enumerated->enum_items &&
		field->type.kind == ASN1TYPED_REF_NAMED && !field->type.module &&
		!field->type.source_name && !field->type.actuals &&
		!field->type.actual_count &&
		field->type.primitive_kind == ASN1TYPED_PRIMITIVE_INVALID &&
		!field->has_class_field_relation;
}

static int
add_ioc_dependency(asn1p_t *tree, asn1typed_module_t *out,
		const asn1typed_type_ref_t *ref, char *error, size_t error_size) {
	asn1p_module_t *source = NULL, *module;
	asn1p_expr_t *decl;
	asn1typed_type_t *type;
	asn1typed_type_kind_e kind;
	const char *file;
	size_t i;
	/* B7b.1 owns this identity, but closure cannot claim success until B7b.2
	 * materializes and traverses the bound instance's semantic body. */
	if(ref->actual_count) {
		asn1typed_bound_instance_t *bound_instance;
		asn1typed_type_ref_t *dependencies = NULL;
		size_t instance_index, dependency_count = 0, dependency_index;
		if(asn1typed_module_add_bound_instance(out, ref, &bound_instance)) {
			set_error(error, error_size,
				"parameterized dependency identity could not be owned");
			return -1;
		}
		instance_index = (size_t)(bound_instance - out->bound_instances);
		if(bound_instance->body_materialized) return 0;
		if(materialize_bound_instance(tree, out, instance_index, error, error_size)) {
			return -1;
		}
		/* Copy all fixed dependencies before recursive closure can append and
		 * reallocate bound_instances[]. */
		bound_instance = &out->bound_instances[instance_index];
		if(bound_instance->body.kind == ASN1TYPED_TYPE_SEQUENCE_OF) {
			asn1typed_type_ref_t element = {0};
			int rc;
			if(asn1typed_type_ref_copy(&element,
					&bound_instance->body.element_type)) {
				set_error(error, error_size,
					"out of memory copying bound SEQUENCE OF element reference");
				return -1;
			}
			rc = add_ioc_dependency(tree, out, &element, error, error_size);
			asn1typed_type_ref_clear(&element);
			return rc;
		}
		for(i = 0; i < bound_instance->body.field_count; ++i) {
			asn1typed_field_t *field = &bound_instance->body.fields[i];
			if(field->type_semantics == ASN1TYPED_FIELD_FIXED_TYPE) {
				if(field->inline_enumerated) {
					set_error(error, error_size,
						"%s.%s: fixed field has unexpected inline ENUMERATED body",
						ref->source_name, field->source_name);
					return -1;
				}
				++dependency_count;
			} else if(field->type_semantics ==
					ASN1TYPED_FIELD_INLINE_ENUMERATED) {
				if(!inline_enum_field_identity_free(field)) {
					set_error(error, error_size,
						"%s.%s: malformed inline ENUMERATED field ownership",
						ref->source_name, field->source_name);
					return -1;
				}
			} else if(field->type_semantics ==
					ASN1TYPED_FIELD_CLASS_FIELD_SELECTED_TYPE) {
				if(!field->has_class_field_relation) {
					set_error(error, error_size,
						"%s.%s: selected bound field has no class-field relation",
						ref->source_name, field->source_name);
					return -1;
				}
			} else {
				set_error(error, error_size,
					"%s.%s: unknown bound field type semantics",
					ref->source_name, field->source_name);
				return -1;
			}
		}
		if(dependency_count) {
			size_t next = 0;
			dependencies = (asn1typed_type_ref_t *)calloc(dependency_count,
				sizeof(*dependencies));
			if(!dependencies) {
				set_error(error, error_size,
					"out of memory copying bound-instance dependencies");
				return -1;
			}
			for(i = 0; i < bound_instance->body.field_count; ++i) {
				asn1typed_field_t *field = &bound_instance->body.fields[i];
				if(field->type_semantics != ASN1TYPED_FIELD_FIXED_TYPE) continue;
				if(asn1typed_type_ref_copy(&dependencies[next], &field->type)) {
					for(dependency_index = 0; dependency_index < next;
						++dependency_index)
						asn1typed_type_ref_clear(&dependencies[dependency_index]);
					free(dependencies);
					set_error(error, error_size,
						"out of memory copying bound-instance field reference");
					return -1;
				}
				++next;
			}
		}
		for(dependency_index = 0; dependency_index < dependency_count;
			++dependency_index) {
			if(add_ioc_dependency(tree, out, &dependencies[dependency_index],
					error, error_size)) {
				for(i = 0; i < dependency_count; ++i)
					asn1typed_type_ref_clear(&dependencies[i]);
				free(dependencies);
				return -1;
			}
		}
		for(i = 0; i < dependency_count; ++i)
			asn1typed_type_ref_clear(&dependencies[i]);
		free(dependencies);
		return 0;
	}
	if(ref->kind == ASN1TYPED_REF_PRIMITIVE) return 0;
	if(!ref->module || !ref->source_name) {
		set_error(error, error_size, "IOC dependency has incomplete module-qualified identity");
		return -1;
	}
	for(i = 0; i < out->type_count; ++i)
		if(!strcmp(out->types[i].identity.module, ref->module) &&
			!strcmp(out->types[i].identity.source_name, ref->source_name)) return 0;
	TQ_FOR(module, &tree->modules, mod_next)
		if(module->ModuleName && !strcmp(module->ModuleName, ref->module)) {
			source = module;
			break;
		}
	if(!source) {
		set_error(error, error_size, "IOC dependency module '%s' not found", ref->module);
		return -1;
	}
	decl = strncmp(ref->source_name, "$inline$", 8) ? named_declaration(source, ref->source_name) : inline_declaration(source, ref->source_name);
	if(!decl || (decl->meta_type != AMT_TYPE && decl->meta_type != AMT_TYPEREF) ||
		decl->lhs_params || decl->rhs_pspecs ||
		(kind = kind_of_type(terminal_type(decl))) == (asn1typed_type_kind_e)-1) {
		set_error(error, error_size, "unresolved or unsupported IOC dependency '%s.%s'",
			ref->module, ref->source_name);
		return -1;
	}
	file = source->source_file_name ? source->source_file_name : out->location.file;
	if(asn1typed_module_add_type_identity(out, ref->module, ref->source_name, kind, file,
			decl->_lineno > 0 ? (unsigned)decl->_lineno : 0, &type)) {
		set_error(error, error_size, "out of memory storing IOC dependency");
		return -1;
	}
    if(!strncmp(type->identity.source_name, "$inline$", 8)) {
        /* Anonymous primitive elements usually have no parser Identifier.
         * Supply the owned path on a borrowed view, without changing the AST. */
        asn1p_expr_t view = *decl;
        view.Identifier = type->identity.source_name;
        return populate_type(tree, type, &view, file, error, error_size);
    }
	return populate_type(tree, type, decl, file, error, error_size);
}

static int close_inline_dependencies(asn1p_t *tree, asn1typed_module_t *out,
        char *error, size_t size) {
    size_t i, j;
    for(i = 0; i < out->type_count; ++i) {
        size_t count = out->types[i].field_count + out->types[i].alternative_count +
            (out->types[i].kind == ASN1TYPED_TYPE_SEQUENCE_OF ? 1 : 0);
        for(j = 0; j < count; ++j) {
            asn1typed_type_t *t = &out->types[i];
            const asn1typed_type_ref_t *ref;
            asn1typed_type_ref_t copy = {0};
            if(j < t->field_count) ref = &t->fields[j].type;
            else if(j < t->field_count + t->alternative_count)
                ref = &t->alternatives[j - t->field_count].type_ref;
            else ref = &t->element_type;
            if(ref->kind != ASN1TYPED_REF_NAMED || !ref->source_name ||
                    strncmp(ref->source_name, "$inline$", 8)) continue;
            if(asn1typed_type_ref_copy(&copy, ref)) { set_error(error, size, "out of memory copying inline dependency"); return -1; }
            if(add_ioc_dependency(tree, out, &copy, error, size)) {
                asn1typed_type_ref_clear(&copy); return -1;
            }
            asn1typed_type_ref_clear(&copy);
        }
    }
    return 0;
}

int
asn1typed_extract_message(asn1p_t *tree, const char *module_name,
		const char *message_name, asn1typed_module_t *out,
		char *error, size_t error_size) {
	asn1p_module_t *source;
	asn1p_expr_t *message = NULL, *set;
	asn1p_expr_t *message_body, *container_use;
	asn1typed_type_t *type;
	const char *file;
	size_t i, j;
	if(error && error_size) error[0] = '\0';
	if(out) memset(out, 0, sizeof(*out));
	if(!tree || !module_name || !message_name || !out) {
		set_error(error, error_size, "invalid IOC extractor arguments");
		return -1;
	}
	TQ_FOR(source, &tree->modules, mod_next) {
		if(source->ModuleName && !strcmp(source->ModuleName, module_name)) {
			message = named_declaration(source, message_name);
			break;
		}
	}
	if(!message || message->meta_type != AMT_TYPE ||
		!(set = message_object_set(tree, message))) {
		set_error(error, error_size, "missing or invalid IOC object-set association for '%s'", message_name);
		return -1;
	}
	if(!set->ioc_table || (set->ioc_table->rows && !set->ioc_table->row) ||
		(!set->ioc_table->rows && !set->ioc_table->extensible)) {
		set_error(error, error_size, "missing IOC table or non-extensible empty IOC table for '%s'", message_name);
		return -1;
	}
	file = source->source_file_name ? source->source_file_name : "<unknown>";
	if(asn1typed_module_init(out, module_name, file, 1) ||
		asn1typed_module_add_type(out, message_name, ASN1TYPED_TYPE_SEQUENCE,
			file, message->_lineno > 0 ? (unsigned)message->_lineno : 0, &type)) {
		set_error(error, error_size, "out of memory storing IOC message");
		goto fail;
	}
	out->tag_default = module_tag_default(source);
	message_body = terminal_type(message);
	container_use = message_body ? TQ_FIRST(&message_body->members) : NULL;
	if(!container_use || put_parameterized_object_set_ref(tree,
			&type->ioc_container, container_use, error, error_size)) goto fail;
	type->has_ioc_table = 1;
	type->ioc_object_set_is_extensible = !!set->ioc_table->extensible;
	{
		asn1p_expr_t *marker = TQ_NEXT(container_use, next);
		type->is_extensible = marker && marker->expr_type == A1TC_EXTENSIBLE;
	}
	for(i = 0; i < set->ioc_table->rows; ++i)
		if(extract_ioc_row(tree, type, set->ioc_table->row[i], file, error, error_size))
			goto fail;
	/* IOC rows are flattened fields, not the physical SEQUENCE root layout. */
	asn1typed_sequence_set_extension_unsupported(type);
	for(i = 0; i < out->type_count; ++i) {
		for(j = 0; j < out->types[i].field_count; ++j) {
			asn1typed_field_t *field = &out->types[i].fields[j];
			switch(field->type_semantics) {
			case ASN1TYPED_FIELD_FIXED_TYPE:
				if(field->inline_enumerated) {
					set_error(error, error_size,
						"%s.%s: fixed field has unexpected inline ENUMERATED body",
						out->types[i].identity.source_name, field->source_name);
					goto fail;
				}
				if(add_ioc_dependency(tree, out, &field->type,
						error, error_size)) goto fail;
				break;
			case ASN1TYPED_FIELD_INLINE_ENUMERATED:
				if(!inline_enum_field_identity_free(field)) {
					set_error(error, error_size,
						"%s.%s: malformed inline ENUMERATED field ownership",
						out->types[i].identity.source_name, field->source_name);
					goto fail;
				}
				break;
			case ASN1TYPED_FIELD_CLASS_FIELD_SELECTED_TYPE:
				if(!field->has_class_field_relation) {
					set_error(error, error_size,
						"%s.%s: selected class-field type has no relation",
						out->types[i].identity.source_name, field->source_name);
					goto fail;
				}
				break;
			default:
				set_error(error, error_size,
					"%s.%s: unknown field type semantics",
					out->types[i].identity.source_name, field->source_name);
				goto fail;
			}
		}
		if(out->types[i].kind == ASN1TYPED_TYPE_CHOICE) {
			for(j = 0; j < out->types[i].alternative_count; ++j) {
				if(out->types[i].alternatives[j].inline_enumerated) continue;
				/* Adding a dependency may realloc the type array. */
				asn1typed_type_ref_t ref =
					out->types[i].alternatives[j].type_ref;
				if(add_ioc_dependency(tree, out, &ref, error, error_size))
					goto fail;
			}
		}
		if(out->types[i].kind == ASN1TYPED_TYPE_SEQUENCE_OF) {
			/* element_type lives inside the reallocatable array: copy it first. */
			asn1typed_type_ref_t ref = out->types[i].element_type;
			if(add_ioc_dependency(tree, out, &ref, error, error_size)) goto fail;
		}
	}
	return 0;
fail:
	asn1typed_module_clear(out);
	return -1;
}

static asn1p_expr_t *
physical_named_declaration(asn1p_t *tree, const char *module_name, const char *name) {
	asn1p_module_t *module;
	TQ_FOR(module, &tree->modules, mod_next)
		if(module->ModuleName && !strcmp(module->ModuleName, module_name)) return named_declaration(module, name);
	return NULL;
}

/* Ordinary graphs never enter the IOC specialization/materialization path.
 * Validate the borrowed subtree before population; budgets charge repeated
 * alias-body visits too. The finite AST depth guard bounds C recursion. */
static int
ordinary_check_ast(asn1p_t *tree, asn1p_expr_t *node, const char *owner,
        const asn1typed_graph_limits_t *limits, size_t *nodes, unsigned depth,
        const ordinary_profile_t *profile,
        char *error, size_t size) {
    asn1p_expr_t *child;
    if(depth > 128 || *nodes >= limits->max_ast_nodes) {
        set_error(error, size, "%s: ordinary graph AST limit exceeded", owner);
        return -1;
    }
    ++*nodes;
    if(node->is_extension_addition_group &&
       (node->is_extension_addition_group != 1 || node->expr_type != ASN_CONSTR_SEQUENCE ||
        node->Identifier || node->marker.flags != EM_OPTIONAL || node->marker.default_value ||
        node->lhs_params || node->rhs_pspecs || !TQ_FIRST(&node->members))) {
        set_error(error, size, "%s: malformed extension addition group", owner); return -1;
    }
    if(node->lhs_params && node != profile->generic) {
        set_error(error, size, "%s.%s: ordinary type parameters unsupported (%s)",
            owner, node->Identifier ? node->Identifier : "<anonymous>",
            node->reference ? asn1p_ref_string(node->reference) : "template");
        return -1;
    }
    if(profile->generic && node != profile->generic && inline_constructed(node)) {
        set_error(error, size, "%s: inline constructed parameter body unsupported", owner); return -1;
    }
    if(ordinary_formal(profile, node) >= 0 && (node->constraints || node->combined_constraints ||
            node->rhs_pspecs || node->marker.default_value)) {
        set_error(error, size, "%s: constrained/default formal use unsupported", owner); return -1;
    }
    if(node->expr_type == A1TC_REFERENCE && ordinary_formal(profile, node) < 0) {
        asn1p_expr_t *target = ordinary_reference_target(tree, node);
        asn1typed_type_ref_t test = {0};
        if(node->rhs_pspecs) {
            asn1p_expr_t *arg;
            TQ_FOR(arg, &node->rhs_pspecs->members, next) {
                if(*nodes >= limits->max_ast_nodes) {
                    set_error(error, size, "%s: ordinary graph AST limit exceeded", owner); return -1;
                }
                ++*nodes;
            }
            if(ordinary_parameter_ref(tree, &test, node, profile)) {
                set_error(error, size, "%s.%s: unsupported ordinary type actuals or inconsistent specialization cache", owner, node->Identifier ? node->Identifier : "<anonymous>"); return -1;
            }
            asn1typed_type_ref_clear(&test);
        } else if(!target || target->lhs_params || !node->reference || (node->reference->ref_expr != target && !(profile->generic && !node->reference->ref_expr))) {
            set_error(error, size, "%s.%s: unresolved or inconsistent ordinary reference cache",
                owner, node->Identifier ? node->Identifier : "<anonymous>");
            return -1;
        }
    }
    if((node->expr_type == ASN_CONSTR_SEQUENCE || node->expr_type == ASN_CONSTR_CHOICE) &&
            (node->constraints || node->combined_constraints)) {
        set_error(error, size, "%s.%s: ordinary constructed constraints unsupported",
            owner, node->Identifier ? node->Identifier : "<anonymous>");
        return -1;
    }
    TQ_FOR(child, &node->members, next)
        if(ordinary_check_ast(tree, child, owner, limits, nodes, depth + 1, profile, error, size)) return -1;
    return 0;
}

static int
ordinary_inherited_size(const asn1p_constraint_t *constraint,
        asn1typed_size_constraint_t *out) {
    if(constraint && !use_size_tree_clean(constraint, 0)) return -1;
    if(extract_size_constraint(constraint, out, 1) ||
            (out->has_size_constraint && out->lower_bound < 0)) return -1;
    return 0;
}

static int
ordinary_size_equal(const asn1typed_size_constraint_t *a,
        const asn1typed_size_constraint_t *b) {
    return a->has_size_constraint == b->has_size_constraint &&
        a->lower_bound == b->lower_bound && a->upper_bound == b->upper_bound &&
        a->is_extensible == b->is_extensible &&
        a->has_extension_addition == b->has_extension_addition &&
        a->extension_lower_bound == b->extension_lower_bound &&
        a->extension_upper_bound == b->extension_upper_bound;
}

/* No new declared restriction is supported on a constructed alias. The
 * fixer's inherited SIZE is usable only when every alias layer agrees with
 * the terminal list, including root and known extension-addition bounds. */
static int
ordinary_alias_constraints(asn1p_expr_t *alias, asn1p_expr_t *body,
        asn1typed_type_kind_e kind) {
    asn1typed_size_constraint_t inherited = {0}, terminal = {0}, declared = {0};
    const asn1p_constraint_t *effective;
    if(alias->constraints) return -1;
    if(kind != ASN1TYPED_TYPE_SEQUENCE_OF)
        return alias->combined_constraints ? -1 : 0;
    effective = body->combined_constraints ? body->combined_constraints : body->constraints;
    if(ordinary_inherited_size(effective, &terminal) ||
            ordinary_inherited_size(alias->combined_constraints, &inherited) ||
            !ordinary_size_equal(&terminal, &inherited)) return -1;
    if(body->constraints &&
            (ordinary_inherited_size(body->constraints, &declared) ||
             !ordinary_size_equal(&terminal, &declared))) return -1;
    return 0;
}

static int
ordinary_add_dependency(asn1p_t *tree, asn1typed_module_t *out,
        const asn1typed_type_ref_t *ref, const asn1typed_graph_limits_t *limits,
        size_t *nodes, char *error, size_t size) {
    asn1p_module_t *module = NULL, *m;
    asn1p_expr_t *decl, *body, *alias;
    asn1typed_type_t *type;
    asn1typed_type_kind_e kind;
    const char *file;
    char detail[1024] = {0};
    size_t i;
    unsigned hops;
    ordinary_profile_t profile = {0};
    asn1typed_type_ref_t binding = {0};
    char generic_name[256];
    if(ref->kind == ASN1TYPED_REF_PRIMITIVE) return 0;
    if(ref->kind != ASN1TYPED_REF_NAMED || !ref->module || !ref->source_name) {
        set_error(error, size, "ordinary dependency has incomplete identity"); return -1;
    }
    for(i = 0; i < out->type_count; ++i)
        if(!strcmp(out->types[i].identity.module, ref->module) &&
                !strcmp(out->types[i].identity.source_name, ref->source_name)) return 0;
    if(out->type_count >= limits->max_types) {
        set_error(error, size, "%s.%s: ordinary graph type limit exceeded", ref->module, ref->source_name);
        return -1;
    }
    TQ_FOR(m, &tree->modules, mod_next)
        if(m->ModuleName && !strcmp(m->ModuleName, ref->module)) { module = m; break; }
    if(ref->actual_count) {
        const char *end;
        size_t n;
        if(!ref->actuals || strncmp(ref->source_name, "$type$", 6) || !(end = strchr(ref->source_name + 6, '$'))) goto unsupported;
        n = (size_t)(end - (ref->source_name + 6));
        if(n >= sizeof(generic_name)) goto unsupported;
        memcpy(generic_name, ref->source_name + 6, n); generic_name[n] = 0;
        decl = module ? named_declaration(module, generic_name) : NULL;
        if(!ordinary_template_valid(decl, ref->actual_count)) goto unsupported;
        {
            char *key = ordinary_instance_key(decl->Identifier, ref->actuals, ref->actual_count);
            int equal = key && !strcmp(key, ref->source_name);
            free(key);
            if(!equal) goto unsupported;
        }
        for(i = 0; i < ref->actual_count; ++i)
            if(ref->actuals[i].kind != ASN1TYPED_ACTUAL_TYPE_REFERENCE) goto unsupported;
        profile.generic = decl; profile.instance = ref;
    } else {
        if(ref->actuals) goto unsupported;
        decl = module ? (strncmp(ref->source_name, "$inline$", 8) ?
            named_declaration(module, ref->source_name) : inline_declaration(module, ref->source_name)) : NULL;
        if(decl && decl->lhs_params) goto unsupported;
    }
    if(!decl || (decl->meta_type != AMT_TYPE && decl->meta_type != AMT_TYPEREF)) goto unsupported;
    if(!ref->actual_count && decl->rhs_pspecs) {
        if(ordinary_parameter_ref(tree, &binding, decl, &profile)) goto unsupported;
        profile.generic = ordinary_reference_target(tree, decl);
        profile.instance = &binding;
        if(decl->constraints || decl->combined_constraints) goto unsupported;
    }
    if(ordinary_fixed_choice(tree, &profile)) {
        set_error(detail, sizeof(detail), "ambiguous or inconsistent fixed CHOICE evidence"); goto detail_fail;
    }
    body = profile.generic ? profile.generic : terminal_type(decl);
    if(!body || (kind = kind_of_type(body)) == (asn1typed_type_kind_e)-1) goto unsupported;
    /* Every layer of an alias must be supported. A constrained constructed
     * alias cannot silently borrow the unconstrained terminal shape. */
    if(profile.generic) {
        if(decl != body && ordinary_check_ast(tree, decl, ref->source_name, limits, nodes, 0, &profile, detail, sizeof(detail))) goto detail_fail;
        if(ordinary_check_ast(tree, body, ref->source_name, limits, nodes, 0, &profile, detail, sizeof(detail))) goto detail_fail;
        alias = body;
    } else for(alias = decl, hops = 0; alias && hops < 128; ++hops) {
        if(ordinary_check_ast(tree, alias, ref->source_name, limits, nodes, 0, &profile, detail, sizeof(detail))) goto detail_fail;
        if(alias == body) break;
        if(kind != ASN1TYPED_TYPE_PRIMITIVE &&
                ordinary_alias_constraints(alias, body, kind)) {
            set_error(detail, sizeof(detail), "constrained ordinary alias unsupported"); goto detail_fail;
        }
        alias = referenced_type(alias);
    }
    if(alias != body) goto unsupported;
    file = decl->module && decl->module->source_file_name ? decl->module->source_file_name : "<unknown>";
    if(asn1typed_module_add_type_identity(out, ref->module, ref->source_name, kind, file,
            decl->_lineno > 0 ? (unsigned)decl->_lineno : 0, &type)) {
        set_error(detail, sizeof(detail), "out of memory adding ordinary type"); goto detail_fail;
    }
    if(profile.instance && asn1typed_type_ref_copy(&type->ordinary_instance, profile.instance)) goto detail_fail;
    {
        /* An anonymous inline body needs its owned path in diagnostics. This
         * temporary shallow view is read-only and never retained in the IR. */
        asn1p_expr_t view = *(profile.generic ? body : decl);
        view.Identifier = ref->source_name;
        if(populate_type_profile(tree, type, &view, file, detail, sizeof(detail), &profile)) goto detail_fail;
    }
    asn1typed_type_ref_clear(&binding); return 0;
detail_fail:
    asn1typed_type_ref_clear(&binding);
    set_error(error, size, "%s.%s: %s", ref->module, ref->source_name,
        detail[0] ? detail : "unsupported ordinary semantic body or allocation failure"); return -1;
unsupported:
    asn1typed_type_ref_clear(&binding);
    set_error(error, size, "%s.%s: unresolved or unsupported ordinary declaration", ref->module, ref->source_name);
    return -1;
}

int
asn1typed_extract_root_graph(asn1p_t *tree, const char *module_name,
        const char *root_name, const asn1typed_graph_limits_t *limits,
        asn1typed_module_t *out, char *error, size_t size) {
    const asn1typed_graph_limits_t defaults = {4096, 65536, 262144};
    asn1typed_module_t pending = {0};
    asn1typed_type_ref_t root_ref = {0};
    asn1p_expr_t *root;
    size_t i, j, nodes = 0, references = 0;
    if(error && size) error[0] = 0;
    if(out) memset(out, 0, sizeof(*out));
    if(!limits) limits = &defaults;
    if(!tree || !module_name || !root_name || !out || !limits->max_types ||
            !limits->max_references || !limits->max_ast_nodes) {
        set_error(error, size, "invalid ordinary root graph arguments or limits"); return -1;
    }
    root = physical_named_declaration(tree, module_name, root_name);
    if(!root || !root->module) {
        set_error(error, size, "%s.%s: ordinary root not found", module_name, root_name); return -1;
    }
    if(asn1typed_module_init(&pending, module_name,
            root->module->source_file_name ? root->module->source_file_name : "<unknown>",
            root->_lineno > 0 ? (unsigned)root->_lineno : 0) ||
            asn1typed_type_ref_init(&root_ref, module_name, root_name)) goto allocation;
    pending.tag_default = module_tag_default(root->module);
    if(ordinary_add_dependency(tree, &pending, &root_ref, limits, &nodes, error, size)) goto fail;
    asn1typed_type_ref_clear(&root_ref);
    /* Breadth-first source/member order; no types[] pointer survives an append.
     * Repeated identities (including cycles) return without re-expansion. */
    for(i = 0; i < pending.type_count; ++i) {
        size_t fields = pending.types[i].field_count;
        size_t alternatives = pending.types[i].alternative_count;
        size_t element = pending.types[i].kind == ASN1TYPED_TYPE_SEQUENCE_OF;
        size_t actuals = pending.types[i].ordinary_instance.actual_count;
        size_t count = fields + alternatives + element + actuals;
        for(j = 0; j < count; ++j) {
            asn1typed_type_t *t = &pending.types[i];
            const asn1typed_type_ref_t *ref;
            asn1typed_type_ref_t copy = {0};
            if(j < fields) {
                if(t->fields[j].type_semantics == ASN1TYPED_FIELD_INLINE_ENUMERATED) continue;
                ref = &t->fields[j].type;
            } else if(j < fields + alternatives) {
                asn1typed_choice_alternative_t *a = &t->alternatives[j - fields];
                if(a->inline_enumerated) continue;
                ref = &a->type_ref;
            } else if(j < fields + alternatives + element) ref = &t->element_type;
            else {
                const asn1typed_type_actual_t *a = &t->ordinary_instance.actuals[j - fields - alternatives - element];
                if(asn1typed_type_ref_init(&copy, a->module, a->source_name)) goto allocation;
                ref = &copy;
            }
            if(references >= limits->max_references) {
                set_error(error, size, "%s.%s: ordinary graph reference limit exceeded",
                    t->identity.module, t->identity.source_name); asn1typed_type_ref_clear(&copy); goto fail;
            }
            ++references;
            if(ref != &copy && asn1typed_type_ref_copy(&copy, ref)) goto allocation;
            if(ordinary_add_dependency(tree, &pending, &copy, limits, &nodes, error, size)) {
                asn1typed_type_ref_clear(&copy); goto fail;
            }
            asn1typed_type_ref_clear(&copy);
        }
    }
    *out = pending; return 0;
allocation:
    set_error(error, size, "out of memory owning ordinary root graph");
fail:
    asn1typed_type_ref_clear(&root_ref);
    asn1typed_module_clear(&pending); return -1;
}

static int
physical_class_shape(asn1p_expr_t *class_expr, const char **selected, int *has_presence) {
	asn1p_expr_t *member;
	unsigned seen = 0;
	if(!class_expr || class_expr->expr_type != A1TC_CLASSDEF || !class_expr->Identifier || !class_expr->module || !class_expr->module->ModuleName) return -1;
	*selected = NULL;
	*has_presence = 0;
	TQ_FOR(member, &class_expr->members, next) {
		const char *name = member->Identifier;
		unsigned bit;
		if(!name || name[0] != '&' || member->meta_type != AMT_OBJECTFIELD ||
			member->marker.flags != EM_NOMARK || member->marker.default_value ||
			member->constraints || member->combined_constraints || member->rhs_pspecs || member->lhs_params) return -1;
		++name;
		if(!strcmp(name, "id")) {
			bit = 1;
			if(member->expr_type != A1TC_CLASSFIELD_FTVFS || (!member->unique && !private_class_key(member))) return -1;
		} else if(!strcmp(name, "criticality")) {
			bit = 2;
			if(member->expr_type != A1TC_CLASSFIELD_FTVFS || member->unique) return -1;
		} else if(!strcmp(name, "Value") || !strcmp(name, "Extension")) {
			bit = 4;
			if(member->expr_type != A1TC_CLASSFIELD_TFS || member->unique) return -1;
			*selected = name;
		} else if(!strcmp(name, "presence")) {
			bit = 8;
			if(member->expr_type != A1TC_CLASSFIELD_FTVFS || member->unique) return -1;
		} else return -1;
		if(seen & bit) return -1;
		seen |= bit;
	}
	*has_presence = !!(seen & 8);
	return *selected && ((!strcmp(*selected, "Value") && seen == 15) || (!strcmp(*selected, "Extension") && (seen == 7 || seen == 15))) ? 0 : -1;
}
static int
physical_ioc_cells(asn1p_ioc_row_t *row, const char *selected, int has_presence, asn1p_expr_t **cells) {
	size_t i;
	if(!row || !row->column || row->columns != (has_presence ? 4u : 3u)) return -1;
	for(i = 0; i < row->columns; ++i) {
		const char *name;
		size_t role;
		if(!row->column[i].field || !(name = row->column[i].field->Identifier) || !row->column[i].value) return -1;
		if(*name == '&') ++name;
		if(!strcmp(name, "id")) role = 0;
		else if(!strcmp(name, selected)) role = 1;
		else if(!strcmp(name, "criticality")) role = 2;
		else if(has_presence && !strcmp(name, "presence")) role = 3;
		else return -1;
		if(cells[role]) return -1;
		cells[role] = row->column[i].value;
	}
	return cells[0] && cells[1] && cells[2] && (!has_presence || cells[3]) ? 0 : -1;
}
static int
physical_registry_row(asn1p_t *tree, asn1typed_module_t *out, asn1typed_ioc_registry_t *registry,
		asn1p_ioc_row_t *source, int has_presence, char *error, size_t size) {
	asn1p_expr_t *cells[4] = {NULL, NULL, NULL, NULL};
	asn1p_expr_t value;
	asn1p_ref_t reference;
	asn1typed_ioc_dispatch_row_t row;
	const char *symbol, *name;
	memset(&row, 0, sizeof(row));
	if(physical_ioc_cells(source, registry->selected_class_field_source_name, has_presence, cells) ||
		ioc_id_identity(tree, cells[0], &symbol, &row.has_numeric_id, &row.numeric_id) || !row.has_numeric_id) goto malformed;
	if(symbol) {
		row.symbolic_id = malloc(strlen(symbol) + 1);
		if(!row.symbolic_id) { set_error(error, size, "out of memory owning physical IOC symbolic ID"); return -1; }
		strcpy(row.symbolic_id, symbol);
	}
	name = ioc_criticality_identity(cells[2]);
	if(name && !strcmp(name, "reject")) row.criticality = ASN1TYPED_CRITICALITY_REJECT;
	else if(name && !strcmp(name, "ignore")) row.criticality = ASN1TYPED_CRITICALITY_IGNORE;
	else if(name && !strcmp(name, "notify")) row.criticality = ASN1TYPED_CRITICALITY_NOTIFY;
	else goto malformed;
	if(cells[3]) {
		row.has_presence = 1; name = ioc_presence_identity(cells[3]);
		if(name && !strcmp(name, "mandatory")) row.presence = ASN1TYPED_PRESENCE_MANDATORY;
		else if(name && !strcmp(name, "optional")) row.presence = ASN1TYPED_PRESENCE_OPTIONAL;
		else if(name && !strcmp(name, "conditional")) row.presence = ASN1TYPED_PRESENCE_CONDITIONAL;
		else goto malformed;
	}
    if(cells[1]->meta_type != AMT_TYPE && cells[1]->meta_type != AMT_TYPEREF) goto malformed;
    if((cells[1]->constraints ||
            (cells[1]->expr_type != A1TC_REFERENCE && cells[1]->combined_constraints)) &&
            !(cells[1]->meta_type == AMT_TYPE && cells[1]->expr_type == ASN_BASIC_OCTET_STRING &&
                !cells[1]->rhs_pspecs && is_opaque_contents_constraint(cells[1]->constraints) &&
                (!cells[1]->combined_constraints || is_opaque_contents_constraint(cells[1]->combined_constraints)))) {
        asn1typed_primitive_kind_e primitive = primitive_from_expr(terminal_type(cells[1]));
        asn1typed_size_constraint_t checked_size = {0};
        asn1typed_integer_value_range_t checked_range = {0};
        int valid = primitive_accepts_exact_size(primitive) ?
            !extract_octet_bit_use_size(cells[1], &checked_size) :
            primitive == ASN1TYPED_PRIMITIVE_INTEGER ?
            !extract_integer_use_range(cells[1], &checked_range) : 0;
        free(checked_range.tail); free(checked_range.extension_additions);
        if(!valid) {
            set_error(error, size, "%s.%s: unsupported constrained IOC payload evidence", registry->object_set_source_name, registry->selected_class_field_source_name);
            free(row.symbolic_id); return -1;
        }
        asn1typed_type_t *owned;
        asn1typed_type_kind_e kind = kind_of_type(terminal_type(cells[1]));
        size_t key_size = strlen(registry->object_set_source_name) + 64;
        char *key = malloc(key_size);
        const char *file = cells[1]->module && cells[1]->module->source_file_name ? cells[1]->module->source_file_name : out->location.file;
        if(!key) { set_error(error, size, "out of memory naming constrained IOC payload"); free(row.symbolic_id); return -1; }
        snprintf(key, key_size, "$inline$@payload$%s$Id%" PRIuMAX, registry->object_set_source_name, (uintmax_t)row.numeric_id);
        value = *cells[1];
        value.Identifier = key;
        if(value.rhs_pspecs || value.lhs_params || kind != ASN1TYPED_TYPE_PRIMITIVE ||
                asn1typed_module_add_type_identity(out, registry->object_set_module, key, kind, file,
                    value._lineno > 0 ? (unsigned)value._lineno : 0, &owned) ||
                populate_type(tree, owned, &value, file, error, size) ||
                asn1typed_type_ref_init(&row.payload_type, registry->object_set_module, key)) {
            free(key); free(row.symbolic_id);
            if(error && size && !error[0]) set_error(error, size, "unsupported constrained IOC payload ownership");
            return -1;
        }
        free(key);
        goto add_row;
    }
	value = *cells[1];
	if(value.meta_type != AMT_TYPE && value.meta_type != AMT_TYPEREF) goto malformed;
	if(value.expr_type == A1TC_REFERENCE && value.reference) {
		reference = *value.reference; reference.ref_expr = ioc_resolve(tree, cells[1], value.reference); value.reference = &reference;
	}
	if(value.rhs_pspecs || kind_of_type(terminal_type(&value)) == (asn1typed_type_kind_e)-1 || put_ref(&row.payload_type, &value)) goto malformed;
add_row:
	if(asn1typed_ioc_registry_add_row(registry, &row)) {
		free(row.symbolic_id); asn1typed_type_ref_clear(&row.payload_type); set_error(error, size, "out of memory owning physical IOC dispatch row"); return -1;
	}
	free(row.symbolic_id); asn1typed_type_ref_clear(&row.payload_type); return 0;
malformed:
	free(row.symbolic_id);
	asn1typed_type_ref_clear(&row.payload_type);
	set_error(error, size, "malformed or unresolved physical IOC row numeric ID/payload/criticality/presence"); return -1;
}
static int
physical_register_binding(asn1p_t *tree, asn1typed_module_t *out, size_t index, char *error, size_t size) {
	asn1typed_bound_instance_t *instance = &out->bound_instances[index];
	asn1p_expr_t *set, *class_expr, *generic, *specialization, *body, *member;
	const char *selected, *stage = "actual key";
	size_t registry_index, ordinal = 0, j;
	int has_presence;
	if(instance->identity.actual_count != 1 || !instance->identity.actuals) goto malformed;
	stage = "fixed object-set table";
	set = physical_named_declaration(tree, instance->identity.actuals[0].module, instance->identity.actuals[0].source_name);
	if(!set || !set->ioc_table || (set->ioc_table->rows && !set->ioc_table->row) || (!set->ioc_table->rows && !set->ioc_table->extensible)) goto malformed;
	stage = "class shape or specialization";
	class_expr = ioc_resolve(tree, set, set->reference);
	if(physical_class_shape(class_expr, &selected, &has_presence) || find_instance_specialization(tree, &instance->identity, &generic, &specialization, error, size)) goto malformed;
	stage = "physical component roles";
	body = terminal_type(specialization);
	if(!body || body->expr_type != ASN_CONSTR_SEQUENCE) goto malformed;
	/* UNIQUE id provenance is not recoverable solely from its owned fixed ref. */
	TQ_FOR(member, &body->members, next) {
		const char *role;
		asn1p_ref_t prefix;
		if(ordinal >= 3 || !member->reference || member->reference->comp_count != 2 || !member->reference->components || !member->reference->components[0].name || !(role = member->reference->components[1].name)) goto malformed;
		if(strcmp(role, ordinal == 0 ? "&id" : ordinal == 1 ? "&criticality" : !strcmp(selected, "Value") ? "&Value" : "&Extension")) goto malformed;
		prefix = *member->reference; prefix.comp_count = 1; prefix.ref_expr = NULL;
		if(ioc_resolve(tree, member, &prefix) != class_expr) goto malformed;
		++ordinal;
	}
    if(ordinal == 3 && set->ioc_table->rows == 0 && set->ioc_table->extensible) {
        asn1p_expr_t *key_field = TQ_FIRST(&class_expr->members);
        if(private_class_key(key_field)) {
            if(asn1typed_bound_instance_set_empty_private_binding(out, index)) goto malformed;
            return 0;
        }
    }
	if(ordinal != 3 || asn1typed_module_add_ioc_registry(out, class_expr->module->ModuleName, class_expr->Identifier, set->module->ModuleName, set->Identifier, selected, &registry_index)) goto malformed;
	if(out->ioc_registries[registry_index].evidence == ASN1TYPED_WIRE_EVIDENCE_UNAVAILABLE) {
		for(j = 0; j < set->ioc_table->rows; ++j)
			if(physical_registry_row(tree, out, &out->ioc_registries[registry_index], set->ioc_table->row[j], has_presence, error, size)) return -1;
		if(asn1typed_ioc_registry_set_evidence(&out->ioc_registries[registry_index], set->ioc_table->rows, !!set->ioc_table->extensible) ||
			asn1typed_ioc_registry_finalize(&out->ioc_registries[registry_index], error, size) != ASN1TYPED_WIRE_FINALIZE_OK) return -1;
	}
	if(asn1typed_bound_instance_set_ioc_binding(out, index, registry_index, 0, 1, 2) ||
		asn1typed_bound_instance_ioc_binding_finalize(out, index, error, size) != ASN1TYPED_WIRE_FINALIZE_OK) {
		if(error && size && !error[0]) set_error(error, size, "unsupported physical IOC selector binding");
		return -1;
	}
	return 0;
malformed:
	set_error(error, size, "unsupported physical IOC %s source evidence for %s.%s", stage, instance->identity.module, instance->identity.source_name); return -1;
}
static int
physical_close_type(asn1p_t *tree, asn1typed_module_t *out, size_t index, char *error, size_t size) {
	size_t j;
	for(j = 0; j < out->types[index].field_count; ++j) {
		asn1typed_field_t *f = &out->types[index].fields[j];
		asn1typed_type_ref_t copy = {0};
		if(f->type_semantics == ASN1TYPED_FIELD_INLINE_ENUMERATED && inline_enum_field_identity_free(f)) continue;
		if(f->type_semantics != ASN1TYPED_FIELD_FIXED_TYPE || asn1typed_type_ref_copy(&copy, &f->type)) goto malformed;
		if(add_ioc_dependency(tree, out, &copy, error, size)) { asn1typed_type_ref_clear(&copy); return -1; }
		asn1typed_type_ref_clear(&copy);
	}
	for(j = 0; j < out->types[index].alternative_count; ++j) {
		asn1typed_type_ref_t copy = {0};
        if(out->types[index].alternatives[j].inline_enumerated) continue;
		if(asn1typed_type_ref_copy(&copy, &out->types[index].alternatives[j].type_ref)) goto malformed;
		if(add_ioc_dependency(tree, out, &copy, error, size)) { asn1typed_type_ref_clear(&copy); return -1; }
		asn1typed_type_ref_clear(&copy);
	}
	if(out->types[index].kind == ASN1TYPED_TYPE_SEQUENCE_OF) {
		asn1typed_type_ref_t copy = {0};
		if(asn1typed_type_ref_copy(&copy, &out->types[index].element_type)) goto malformed;
		if(add_ioc_dependency(tree, out, &copy, error, size)) { asn1typed_type_ref_clear(&copy); return -1; }
		asn1typed_type_ref_clear(&copy);
	}
	return 0;
malformed:
	set_error(error, size, "unsupported physical message dependency or out of memory copying reference"); return -1;
}
/* Frozen explicit CONTAINING roots and the NG-RAN handover containers, which
 * plain OCTET STRING IEs carry. Container-based setup/modify requests
 * retain the established single-ProtocolIE-Container path. All other roots
 * must pass the ordinary shape and root-specific extension binding checks. */
static int
physical_transfer_root_selected(const char *module_name, const char *root_name) {
    static const char *const roots[] = {
        "HandoverCommandTransfer",
        "HandoverPreparationUnsuccessfulTransfer",
        "HandoverRequestAcknowledgeTransfer",
        "HandoverRequiredTransfer",
        "HandoverResourceAllocationUnsuccessfulTransfer",
        "LastVisitedNGRANCellInformation",
        "PDUSessionResourceModifyConfirmTransfer",
        "PDUSessionResourceModifyIndicationTransfer",
        "PDUSessionResourceModifyIndicationUnsuccessfulTransfer",
        "PDUSessionResourceModifyResponseTransfer",
        "PDUSessionResourceModifyUnsuccessfulTransfer",
        "PDUSessionResourceNotifyReleasedTransfer",
        "PDUSessionResourceNotifyTransfer",
        "PDUSessionResourceReleaseCommandTransfer",
        "PDUSessionResourceReleaseResponseTransfer",
        "PDUSessionResourceSetupResponseTransfer",
        "PDUSessionResourceSetupUnsuccessfulTransfer",
        "PathSwitchRequestAcknowledgeTransfer",
        "PathSwitchRequestSetupFailedTransfer",
        "PathSwitchRequestTransfer",
        "PathSwitchRequestUnsuccessfulTransfer",
        "SecondaryRATDataUsageReportTransfer",
        "SourceNGRANNode-ToTargetNGRANNode-TransparentContainer",
        "TargetNGRANNode-ToSourceNGRANNode-FailureTransparentContainer",
        "TargetNGRANNode-ToSourceNGRANNode-TransparentContainer",
        "UEContextResumeRequestTransfer",
        "UEContextResumeResponseTransfer",
        "UEContextSuspendRequestTransfer"
    };
    size_t i;
    if(strcmp(module_name, "NGAP-IEs")) return 0;
    for(i = 0; i < sizeof(roots) / sizeof(roots[0]); ++i)
        if(!strcmp(root_name, roots[i])) return 1;
    return 0;
}
/* Root contract before closure: a direct extensible root-only SEQUENCE whose
 * components are fixed named references in source order, MANDATORY/OPTIONAL,
 * and whose last component alone is the OPTIONAL iE-Extensions container. */
static int
physical_transfer_root_shape(asn1p_expr_t *decl, const asn1typed_type_t *root, char *error, size_t size) {
	const char *why = NULL;
	size_t i;
	if(decl->expr_type != ASN_CONSTR_SEQUENCE || decl->constraints || decl->combined_constraints) why = "root is not a direct unconstrained SEQUENCE";
	else if(root->is_extensible != 1 || root->has_valid_sequence_extension_structure != 1 ||
		root->sequence_root_field_count != root->field_count || root->sequence_known_addition_count) why = "root lacks root-only SEQUENCE extension evidence";
	else if(!root->field_count) why = "root has no components";
	for(i = 0; !why && i < root->field_count; ++i) {
		const asn1typed_field_t *f = &root->fields[i];
		int last = i + 1 == root->field_count;
		if(f->type_semantics != ASN1TYPED_FIELD_FIXED_TYPE || f->inline_enumerated || f->has_class_field_relation ||
			f->ioc.symbolic_id || f->ioc.has_numeric_id || f->default_value.kind != ASN1TYPED_DEFAULT_NONE ||
			f->size_constraint.has_size_constraint || f->value_range.has_value_range ||
			f->type.kind != ASN1TYPED_REF_NAMED || !f->type.module || !f->type.source_name ||
			!strncmp(f->type.source_name, "$inline$", 8)) why = "component is not a fixed named type reference";
		else if(f->presence != ASN1TYPED_PRESENCE_MANDATORY && f->presence != ASN1TYPED_PRESENCE_OPTIONAL) why = "component presence is not MANDATORY or OPTIONAL";
		else if(!last && f->type.actual_count) why = "parameterized component other than iE-Extensions";
		else if(last && (strcmp(f->source_name, "iE-Extensions") || f->presence != ASN1TYPED_PRESENCE_OPTIONAL || f->type.actual_count != 1))
			why = "last component is not OPTIONAL single-set iE-Extensions";
	}
	if(!why) return 0;
	set_error(error, size, "unsupported NGAP Transfer root shape for %s: %s", decl->Identifier, why);
	return -1;
}
/* Root contract after closure: iE-Extensions owns a bounded SEQUENCE OF whose
 * element binding is finalized against an &Extension, never &Value, registry
 * for exactly the object set the root declares. */
static int
physical_transfer_root_binding(const asn1typed_module_t *m, char *error, size_t size) {
	const asn1typed_type_t *root = &m->types[0];
	const asn1typed_type_ref_t *ref = &root->fields[root->field_count - 1].type;
	const asn1typed_bound_instance_t *container = NULL;
	const char *why = "iE-Extensions container instance is not an owned SEQUENCE OF";
	size_t i, element = m->bound_instance_count;
	for(i = 0; i < m->bound_instance_count; ++i)
		if(asn1typed_type_ref_equal(ref, &m->bound_instances[i].identity)) { container = &m->bound_instances[i]; break; }
	if(container && container->body.kind == ASN1TYPED_TYPE_SEQUENCE_OF) {
		why = "iE-Extensions container SIZE lower bound is not positive";
		if(container->body.size_constraint.has_size_constraint && container->body.size_constraint.lower_bound >= 1) {
			why = "iE-Extensions element is not an owned bound SEQUENCE";
			for(i = 0; i < m->bound_instance_count; ++i)
				if(asn1typed_type_ref_equal(&container->body.element_type, &m->bound_instances[i].identity)) { element = i; break; }
		}
	}
	if(element < m->bound_instance_count && m->bound_instances[element].body.kind == ASN1TYPED_TYPE_SEQUENCE) {
		const asn1typed_ioc_binding_t *binding = &m->bound_instances[element].ioc_binding;
		why = "iE-Extensions element has no valid &Extension IOC binding";
		if(binding->has_valid_binding && binding->registry_index < m->ioc_registry_count &&
			m->ioc_registries[binding->registry_index].has_valid_dispatch &&
			!strcmp(m->ioc_registries[binding->registry_index].selected_class_field_source_name, "Extension") &&
			!asn1typed_bound_instance_ioc_binding_validate(m, element, error, size)) {
			/* A container may ignore its parameter; the binding must use the
			 * root's own declared ExtIEs set, not any other &Extension set. */
			const asn1typed_type_actual_t *want = &ref->actuals[0];
			const asn1typed_type_ref_t *bound = &container->body.element_type;
			const asn1typed_ioc_registry_t *registry = &m->ioc_registries[binding->registry_index];
			why = "iE-Extensions binding does not use the root's declared object set";
			if(bound->actual_count == 1 && bound->actuals && want->module && want->source_name &&
				bound->actuals[0].kind == want->kind &&
				bound->actuals[0].module && !strcmp(bound->actuals[0].module, want->module) &&
				bound->actuals[0].source_name && !strcmp(bound->actuals[0].source_name, want->source_name) &&
				registry->object_set_module && !strcmp(registry->object_set_module, want->module) &&
				registry->object_set_source_name && !strcmp(registry->object_set_source_name, want->source_name)) return 0;
		}
	}
	set_error(error, size, "unsupported NGAP Transfer root %s: %s", root->identity.source_name, why);
	return -1;
}
int
asn1typed_extract_physical_message(asn1p_t *tree, const char *module_name, const char *message_name,
		asn1typed_module_t *out, char *error, size_t size) {
	asn1typed_module_t pending;
	asn1p_expr_t *message;
	asn1typed_type_t *root;
	size_t type_index = 0, bound_index = 0, registry_index = 0;
	int transfer_root;
	if(error && size) error[0] = 0;
	if(out) memset(out, 0, sizeof(*out));
	memset(&pending, 0, sizeof(pending));
	if(!tree || !module_name || !message_name || !out) { set_error(error, size, "invalid physical IOC extractor arguments"); return -1; }
	message = physical_named_declaration(tree, module_name, message_name);
	if(!message || message->meta_type != AMT_TYPE || message->lhs_params || message->rhs_pspecs || kind_of_type(terminal_type(message)) != ASN1TYPED_TYPE_SEQUENCE) goto unsupported;
	if(asn1typed_module_init(&pending, module_name, message->module->source_file_name ? message->module->source_file_name : "<unknown>", 1) ||
		asn1typed_module_add_type(&pending, message_name, ASN1TYPED_TYPE_SEQUENCE, pending.location.file, message->_lineno > 0 ? (unsigned)message->_lineno : 0, &root) ||
		populate_type(tree, root, message, pending.location.file, error, size)) goto fail;
	pending.tag_default = module_tag_default(message->module);
	transfer_root = physical_transfer_root_selected(module_name, message_name);
	if(transfer_root) {
		if(physical_transfer_root_shape(message, root, error, size)) goto fail;
	} else if(root->field_count != 1 || root->fields[0].type_semantics != ASN1TYPED_FIELD_FIXED_TYPE || root->fields[0].presence != ASN1TYPED_PRESENCE_MANDATORY || root->fields[0].type.actual_count != 1) goto unsupported;
	while(type_index < pending.type_count || bound_index < pending.bound_instance_count || registry_index < pending.ioc_registry_count) {
		if(type_index < pending.type_count) {
			if(physical_close_type(tree, &pending, type_index++, error, size)) goto fail;
		} else if(bound_index < pending.bound_instance_count) {
			asn1typed_bound_instance_t *b = &pending.bound_instances[bound_index];
			if(b->body.kind == ASN1TYPED_TYPE_SEQUENCE) {
				if(physical_register_binding(tree, &pending, bound_index, error, size)) goto fail;
			} else if(b->body.kind != ASN1TYPED_TYPE_SEQUENCE_OF || b->body.is_extensible || b->body.size_constraint.is_extensible || !b->body.size_constraint.has_size_constraint || b->body.size_constraint.lower_bound < 0 || b->body.size_constraint.upper_bound > 65535) goto unsupported;
			++bound_index;
		} else {
			asn1typed_ioc_registry_t *r = &pending.ioc_registries[registry_index];
			size_t j;
			for(j = 0; j < r->row_count; ++j) {
				asn1typed_type_ref_t copy = {0};
				if(asn1typed_type_ref_copy(&copy, &pending.ioc_registries[registry_index].rows[j].payload_type)) goto unsupported;
				if(add_ioc_dependency(tree, &pending, &copy, error, size)) { asn1typed_type_ref_clear(&copy); goto fail; }
				asn1typed_type_ref_clear(&copy);
			}
			++registry_index;
		}
	}
	if(transfer_root) {
		if(physical_transfer_root_binding(&pending, error, size)) goto fail;
	} else {
		/* The physical message root must hold a collection, not a single field. */
		asn1typed_type_ref_t *ref = &pending.types[0].fields[0].type;
		size_t i;
		for(i = 0; i < pending.bound_instance_count; ++i)
			if(asn1typed_type_ref_equal(ref, &pending.bound_instances[i].identity)) break;
		if(i == pending.bound_instance_count || pending.bound_instances[i].body.kind != ASN1TYPED_TYPE_SEQUENCE_OF) goto unsupported;
	}
	*out = pending; return 0;
unsupported:
	set_error(error, size, "unsupported physical single-container IOC message graph");
fail:
	if(error && size && !error[0]) set_error(error, size, "out of memory owning physical IOC message graph");
	asn1typed_module_clear(&pending); return -1;
}

/* N11 is deliberately separate from physical IE registries. These references
 * identify the complete source table; only the chosen body is materialized by
 * the unchanged physical-message extractor. Source views below are borrowed
 * only until the envelope construction operations deep-copy them. */
static int
envelope_source_ref(asn1typed_type_ref_t *ref, asn1p_expr_t *decl) {
    if(!decl || !decl->Identifier || !decl->module || !decl->module->ModuleName
        || decl->lhs_params || decl->rhs_pspecs) return -1;
    memset(ref, 0, sizeof(*ref)); ref->kind = ASN1TYPED_REF_NAMED;
    ref->module = decl->module->ModuleName; ref->source_name = decl->Identifier;
    return 0;
}
static int
envelope_root_source(asn1p_t *tree, asn1p_expr_t *alternative, size_t ordinal,
        asn1typed_envelope_root_t *root, asn1p_expr_t **class_out, asn1p_expr_t **set_out) {
    static const char *const payload_names[] = {"&InitiatingMessage", "&SuccessfulOutcome", "&UnsuccessfulOutcome"};
    asn1p_expr_t *sequence, *body, *member, *class_expr = NULL, *set = NULL;
    size_t field = 0, role;
    memset(root, 0, sizeof(*root));
    if(!alternative->Identifier || alternative->expr_type != A1TC_REFERENCE || !alternative->reference
        || alternative->marker.flags != EM_NOMARK || alternative->marker.default_value || alternative->constraints || alternative->combined_constraints
        || alternative->lhs_params) return -1;
    sequence = ioc_resolve(tree, alternative, alternative->reference);
    body = terminal_type(sequence);
    if(!sequence || (sequence->meta_type != AMT_TYPE && !(alternative->rhs_pspecs && sequence->meta_type == AMT_TYPEREF)) || !body || body->expr_type != ASN_CONSTR_SEQUENCE
        || sequence->constraints || sequence->combined_constraints) return -1;
    if(alternative->rhs_pspecs) {
        if(put_parameterized_object_set_ref(tree, &root->sequence, alternative, NULL, 0)) return -1;
        root->role = ASN1TYPED_ENVELOPE_CHOICE_EXTENSION;
        root->unsupported_payload = 1;
    } else if(envelope_source_ref(&root->sequence, sequence)) return -1;
    root->source_name = alternative->Identifier; root->source_ordinal = ordinal;
    root->effective_tag_class = owned_tag_class(alternative->tag.tag_class);
    if(alternative->tag.tag_value < 0 || alternative->tag.tag_value > INTMAX_MAX) return -1;
    root->effective_tag_number = (intmax_t)alternative->tag.tag_value;
    TQ_FOR(member, &body->members, next) {
        const asn1p_constraint_t *relation = ioc_relation(member), *setting;
        asn1p_expr_t *member_class, *member_set;
        asn1p_ref_t prefix;
        const char *name;
        if(field >= 3 || !member->Identifier || member->expr_type != A1TC_REFERENCE || member->marker.flags != EM_NOMARK || member->marker.default_value
            || (member->rhs_pspecs && !root->unsupported_payload) || member->lhs_params || !member->reference || member->reference->comp_count != 2
            || !member->reference->components || !member->reference->components[0].name
            || !(name = member->reference->components[1].name) || name[0] != '&'
            || !relation || relation->el_count != (field == 0 ? 1u : 2u)) return -1;
        if(field == 0 ? strcmp(name, root->unsupported_payload ? "&id" : "&procedureCode") : field == 1 ? strcmp(name, "&criticality") : 0) return -1;
        if(field == 2) {
            if(root->unsupported_payload) {
                if(strcmp(name, "&Value")) return -1;
            } else {
            for(role = 0; role < 3; ++role) if(!strcmp(name, payload_names[role])) break;
            if(role == 3) return -1;
            root->role = (asn1typed_envelope_role_e)role;
            }
        }
        prefix = *member->reference; prefix.comp_count = 1; prefix.ref_expr = NULL;
        member_class = ioc_resolve(tree, member, &prefix);
        setting = relation->elements[0];
        if(!setting || setting->type != ACT_EL_VALUE || setting->el_count || !setting->value) return -1;
        member_set = ioc_resolve(tree, member, ioc_set_reference(setting->value));
        if(!member_class || !member_set || (field && (member_class != class_expr || member_set != set))) return -1;
        class_expr = member_class; set = member_set;
        root->field_names[field] = member->Identifier; root->class_field_names[field] = (char *)name + 1;
        root->role_ordinals[field] = field;
        if(field) {
            root->selectors[field - 1] = component_selector(relation);
            if(!root->selectors[field - 1] || strcmp(root->selectors[field - 1], root->field_names[0])) return -1;
        }
        ++field;
    }
    if(field != 3 || envelope_source_ref(&root->procedure_class, class_expr) || envelope_source_ref(&root->object_set, set)) return -1;
    if(root->unsupported_payload) {
        if(!set->ioc_table || set->ioc_table->rows || !set->ioc_table->extensible) return -1;
        root->object_set_is_extensible = 1;
    }
    root->field_count = field; root->evidence = ASN1TYPED_WIRE_EVIDENCE_RESOLVED;
    *class_out = class_expr; *set_out = set; return 0;
}
static int
envelope_criticality_value(const asn1typed_envelope_header_t *header, const char *name, unsigned *value) {
    size_t i;
    if(!name) return -1;
    for(i = 0; i < 3; ++i) if(!strcmp(name, header->criticalities[i].source_name)) {
        *value = (unsigned)header->criticalities[i].per_index; return 0;
    }
    return -1;
}
static int
envelope_class_source(asn1p_t *tree, asn1p_expr_t *class_expr,
        asn1typed_envelope_header_t *header, asn1typed_type_t *criticality, char *error, size_t size) {
    asn1p_expr_t *member, *procedure = NULL, *crit = NULL;
    asn1p_value_t *default_value = NULL;
    unsigned seen = 0;
    size_t i;
    asn1typed_integer_value_range_t range = {0};
    asn1typed_integer_value_range_t class_range = {0};
    if(!class_expr || class_expr->expr_type != A1TC_CLASSDEF || class_expr->constraints || class_expr->combined_constraints) return -1;
    TQ_FOR(member, &class_expr->members, next) {
        const char *name = member->Identifier;
        unsigned bit;
        asn1p_expr_t *type;
        if(!name || name[0] != '&' || member->meta_type != AMT_OBJECTFIELD || member->constraints
            || member->combined_constraints || member->rhs_pspecs || member->lhs_params) return -1;
        if(!strcmp(name, "&InitiatingMessage") || !strcmp(name, "&SuccessfulOutcome") || !strcmp(name, "&UnsuccessfulOutcome")) {
            i = !strcmp(name, "&InitiatingMessage") ? 0u : !strcmp(name, "&SuccessfulOutcome") ? 1u : 2u;
            bit = 1u << i;
            if(member->expr_type != A1TC_CLASSFIELD_TFS || member->unique || member->marker.default_value
                || member->marker.flags != (i == 0 ? EM_NOMARK : EM_OPTIONAL)) return -1;
            header->payload_optional[i] = i != 0;
        } else if(!strcmp(name, "&procedureCode") || !strcmp(name, "&criticality")) {
            int is_code = !strcmp(name, "&procedureCode");
            bit = is_code ? 8u : 16u;
            type = TQ_FIRST(&member->members);
            if(member->expr_type != A1TC_CLASSFIELD_FTVFS || !type || TQ_NEXT(type, next)
                || type->expr_type != A1TC_REFERENCE || !type->reference || type->constraints
                || member->unique != is_code || member->marker.flags != (is_code ? EM_NOMARK : EM_DEFAULT)
                || (is_code ? member->marker.default_value != NULL : member->marker.default_value == NULL)) return -1;
            if(type->combined_constraints) {
                if(!is_code || extract_integer_value_range(type->combined_constraints, &class_range)
                    || !asn1typed_integer_unsigned_empty(&class_range) || !class_range.has_value_range || class_range.tail || class_range.tail_count || class_range.extension_additions || class_range.extension_addition_count) {
                    free(class_range.tail); free(class_range.extension_additions); return -1;
                }
            }
            type = ioc_resolve(tree, member, type->reference);
            if(!type || type->meta_type != AMT_TYPE) return -1;
            if(is_code) procedure = type;
            else { crit = type; default_value = member->marker.default_value; }
        } else return -1;
        if(seen & bit) return -1;
        seen |= bit;
    }
    if(seen != 31 || envelope_source_ref(&header->procedure_type, procedure) || envelope_source_ref(&header->criticality_type, crit)
        || primitive_from_expr(terminal_type(procedure)) != ASN1TYPED_PRIMITIVE_INTEGER
        || extract_integer_value_range(procedure->combined_constraints ? procedure->combined_constraints : procedure->constraints, &range)) return -1;
    if(!asn1typed_integer_unsigned_empty(&range) || !range.has_value_range || range.tail || range.tail_count || range.extension_additions || range.extension_addition_count) { free(range.tail); free(range.extension_additions); return -1; }
    if(class_range.has_value_range && (class_range.lower_bound != range.lower_bound || class_range.upper_bound != range.upper_bound
        || class_range.is_extensible != range.is_extensible)) return -1;
    header->procedure_lower_bound = range.lower_bound; header->procedure_upper_bound = range.upper_bound;
    header->procedure_is_extensible = range.is_extensible;
    if(kind_of_type(terminal_type(crit)) != ASN1TYPED_TYPE_ENUMERATED) return -1;
    criticality->kind = ASN1TYPED_TYPE_ENUMERATED;
    if(populate_type(tree, criticality, crit, "<envelope evidence>", error, size)
        || criticality->enum_item_count != 3 || !criticality->has_valid_per_enumeration_mapping) return -1;
    header->criticality_is_extensible = criticality->is_extensible;
    for(i = 0; i < 3; ++i) {
        header->criticalities[i].source_name = criticality->enum_items[i].source_name;
        header->criticalities[i].source_ordinal = i;
        header->criticalities[i].assigned_number = criticality->enum_items[i].assigned_number;
        header->criticalities[i].per_index = criticality->enum_items[i].per_enumeration_index;
    }
    if(default_value->type == ATV_INTEGER) {
        if(default_value->value.v_integer < 0 || default_value->value.v_integer > 2) return -1;
        header->class_default_criticality = (unsigned)default_value->value.v_integer;
    } else if(default_value->type == ATV_REFERENCED) {
        asn1p_ref_t *ref = default_value->value.reference;
        if(!ref || ref->comp_count != 1 || !ref->components
            || envelope_criticality_value(header, ref->components[0].name, &header->class_default_criticality)) return -1;
    } else return -1;
    header->has_class_default = 1; return 0;
}
static int
envelope_table_row(asn1p_t *tree, const asn1typed_envelope_header_t *header,
        asn1p_ioc_row_t *source, asn1typed_envelope_row_t *row) {
    static const char *const names[5] = {"&InitiatingMessage", "&SuccessfulOutcome", "&UnsuccessfulOutcome", "&procedureCode", "&criticality"};
    asn1p_expr_t *cells[5] = {NULL, NULL, NULL, NULL, NULL};
    unsigned seen = 0;
    size_t i, role;
    const char *symbol;
    memset(row, 0, sizeof(*row));
    if(!source || source->columns != 5 || !source->column) return -1;
    for(i = 0; i < 5; ++i) {
        const char *name;
        if(!source->column[i].field || !(name = source->column[i].field->Identifier)) return -1;
        for(role = 0; role < 5; ++role) if(!strcmp(name, names[role])) break;
        if(role == 5 || (seen & (1u << role))) return -1;
        seen |= 1u << role; cells[role] = source->column[i].value;
    }
    if(ioc_id_identity(tree, cells[3], &symbol, &row->has_numeric_code, &row->numeric_code) || !row->has_numeric_code) return -1;
    row->symbolic_code = (char *)symbol;
    if(cells[4]) {
        if(envelope_criticality_value(header, ioc_criticality_identity(cells[4]), &row->expected_criticality)) return -1;
        /* The fixed parser assigns non-null table cells only from parsed
         * explicit settings; omitted OPTIONAL/DEFAULT cells stay NULL. */
        row->default_provenance = ASN1TYPED_ENVELOPE_DEFAULT_EXPLICIT;
    } else {
        if(!header->has_class_default) return -1;
        row->expected_criticality = header->class_default_criticality;
        row->default_provenance = ASN1TYPED_ENVELOPE_DEFAULT_CLASS;
    }
    for(i = 0; i < 3; ++i) if(cells[i]) {
        asn1p_expr_t *payload;
        if((cells[i]->meta_type != AMT_TYPE && cells[i]->meta_type != AMT_TYPEREF) || cells[i]->expr_type != A1TC_REFERENCE
            || !cells[i]->reference || cells[i]->constraints || cells[i]->rhs_pspecs) return -1;
        payload = ioc_resolve(tree, cells[i], cells[i]->reference);
        if(!payload || payload->meta_type != AMT_TYPE || envelope_source_ref(&row->payloads[i], payload)) return -1;
        row->payload_present[i] = 1;
    }
    return row->payload_present[0] ? 0 : -1;
}
/* Constraint pullup appends referenced object tables but does not publish the
 * outer declaration's extension marker on that table. Recover only the exact
 * supported source-set boundary, never an arbitrary descendant ellipsis. */
static int
envelope_closed_set_shape(const asn1p_constraint_t *ct, unsigned depth) {
    unsigned i;
    if(!ct || depth > 64 || ct->presence != ACPRES_DEFAULT || ct->range_start || ct->range_stop) return -1;
    if(ct->type == ACT_CA_UNI || ct->type == ACT_CA_SET || ct->type == ACT_CA_CSV) {
        if(!ct->el_count || !ct->elements || ct->value || ct->containedSubtype
            || (ct->type == ACT_CA_CSV && ct->el_count != 1)) return -1;
        for(i = 0; i < ct->el_count; ++i) if(envelope_closed_set_shape(ct->elements[i], depth + 1)) return -1;
        return 0;
    }
    if(ct->el_count || ct->elements || (ct->value && ct->containedSubtype)) return -1;
    if(ct->type == ACT_EL_VALUE)
        return ct->value && !ct->containedSubtype && (ct->value->type == ATV_UNPARSED || ct->value->type == ATV_REFERENCED) ? 0 : -1;
    if(ct->type == ACT_EL_TYPE) {
        /* Pullup may clear the already-resolved contained subtype. The fixed
         * object table and class association are validated independently. */
        if(ct->value) return -1;
        return !ct->containedSubtype || ioc_set_reference(ct->containedSubtype) ? 0 : -1;
    }
    return -1;
}
static int
envelope_set_boundary(asn1p_expr_t *set, int *extensible) {
    const asn1p_constraint_t *ct = set->constraints, *marker;
    if(!ct) return -1;
    if(ct->type == ACT_CA_CSV && ct->el_count == 2) {
        if(ct->el_count != 2 || !ct->elements || ct->presence != ACPRES_DEFAULT || ct->value || ct->containedSubtype || ct->range_start || ct->range_stop
            || envelope_closed_set_shape(ct->elements[0], 0) || !(marker = ct->elements[1])
            || marker->type != ACT_EL_EXT || marker->presence != ACPRES_DEFAULT || marker->el_count || marker->elements || marker->value || marker->containedSubtype
            || marker->range_start || marker->range_stop) return -1;
        *extensible = 1; return 0;
    }
    if(envelope_closed_set_shape(ct, 0) || set->ioc_table->extensible) return -1;
    *extensible = 0; return 0;
}
int
asn1typed_extract_target_envelope(asn1p_t *tree, const char *pdu_module, const char *pdu_name,
        const char *body_module, const char *body_name, asn1typed_target_envelope_t *out, char *error, size_t size) {
    asn1typed_target_envelope_t pending = {0};
    asn1typed_envelope_header_t header = {0};
    asn1typed_envelope_root_t roots[4] = {{0}};
    asn1typed_type_ref_t target = {0};
    asn1typed_type_t criticality = {0};
    asn1p_expr_t *pdu, *pdu_body, *body, *member, *class_expr = NULL, *set = NULL;
    const char *stage = "PDU identity/CHOICE structure";
    size_t count = 0, i;
    int extension_seen = 0;
    if(error && size) error[0] = 0;
    if(out) memset(out, 0, sizeof(*out));
    if(!tree || !pdu_module || !pdu_name || !body_module || !body_name || !out) goto fail;
    pdu = physical_named_declaration(tree, pdu_module, pdu_name);
    body = physical_named_declaration(tree, body_module, body_name);
    pdu_body = terminal_type(pdu);
    if(!pdu || !pdu_body || pdu->meta_type != AMT_TYPE || pdu_body->expr_type != ASN_CONSTR_CHOICE
        || pdu->constraints || pdu->combined_constraints || !body || body->meta_type != AMT_TYPE
        || kind_of_type(terminal_type(body)) != ASN1TYPED_TYPE_SEQUENCE
        || envelope_source_ref(&header.pdu, pdu) || envelope_source_ref(&target, body)) goto fail;
    stage = "root physical class/selector evidence";
    TQ_FOR(member, &pdu_body->members, next) {
        asn1p_expr_t *root_class, *root_set;
        if(member->expr_type == A1TC_EXTENSIBLE) {
            if(extension_seen) goto fail;
            extension_seen = 1; continue;
        }
        if(extension_seen || count >= 4 || envelope_root_source(tree, member, count, &roots[count], &root_class, &root_set)) goto fail;
        if(!roots[count].unsupported_payload) {
            if(class_expr && (root_class != class_expr || root_set != set)) goto fail;
            class_expr = root_class; set = root_set;
        }
        ++count;
    }
    if(!((count == 3 && extension_seen) || (count == 4 && !extension_seen)) || !set || !set->ioc_table || !set->ioc_table->rows || !set->ioc_table->row
        || ioc_resolve(tree, set, set->reference) != class_expr
        || envelope_source_ref(&header.procedure_class, class_expr) || envelope_source_ref(&header.object_set, set)) goto fail;
    header.declared_root_count = count; header.choice_is_extensible = extension_seen;
    header.declared_row_count = set->ioc_table->rows;
    if(envelope_set_boundary(set, &header.object_set_is_extensible)) goto fail;
    stage = "class OPTIONAL/DEFAULT and scalar source evidence";
    if(envelope_class_source(tree, class_expr, &header, &criticality, error, size)) goto fail;
    header.evidence = ASN1TYPED_WIRE_EVIDENCE_RESOLVED;
    if(asn1typed_target_envelope_set_header(&pending, &header) || asn1typed_target_envelope_set_target(&pending, &target)) goto fail;
    for(i = 0; i < count; ++i) {
        if(!roots[i].unsupported_payload) { roots[i].procedure_type = header.procedure_type; roots[i].criticality_type = header.criticality_type; }
        if(asn1typed_target_envelope_add_root(&pending, &roots[i])) goto fail;
    }
    stage = "complete procedure table row evidence";
    for(i = 0; i < set->ioc_table->rows; ++i) {
        asn1typed_envelope_row_t row;
        if(envelope_table_row(tree, &header, set->ioc_table->row[i], &row) || asn1typed_target_envelope_add_row(&pending, &row)) goto fail;
    }
    stage = "finalized target-envelope evidence";
    if(asn1typed_target_envelope_finalize(&pending, error, size) != ASN1TYPED_WIRE_FINALIZE_OK) goto fail;
    for(i = 0; i < 4; ++i) if(roots[i].sequence.actual_count) asn1typed_type_ref_clear(&roots[i].sequence);
    asn1typed_type_clear(&criticality); *out = pending; return 0;
fail:
    for(i = 0; i < 4; ++i) if(roots[i].sequence.actual_count) asn1typed_type_ref_clear(&roots[i].sequence);
    if(error && size && !error[0]) set_error(error, size, "unsupported/unavailable target-envelope %s or allocation failure", stage);
    asn1typed_type_clear(&criticality); asn1typed_target_envelope_clear(&pending); return -1;
}
