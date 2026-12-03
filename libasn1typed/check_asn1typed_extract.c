#include "asn1typed_extract.h"
#ifndef T6_FIXTURE
#define T6_FIXTURE "fixtures/visible-string-size-t6.asn1"
#endif
#ifndef T7_FIXTURE
#define T7_FIXTURE "fixtures/integer-value-range.asn1"
#endif
#ifndef T8_FIXTURE
#define T8_FIXTURE "fixtures/integer-permitted-set-t8.asn1"
#endif
#include <asn1fix.h>

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef T5_FIXTURE
#define T5_FIXTURE "fixtures/parameterized-reference-b7a.asn1"
#endif

void check_asn1typed_ioc(void);
void check_asn1typed_multimodule(void);

static asn1typed_type_t *
find_type(asn1typed_module_t *module, const char *name) {
	size_t i;
	for(i = 0; i < module->type_count; ++i)
		if(!strcmp(module->types[i].identity.source_name, name))
			return &module->types[i];
	return NULL;
}

static void
assert_ir_cleared(asn1typed_module_t *ir) {
	assert(ir->source_name == NULL);
	assert(ir->location.file == NULL);
	assert(ir->types == NULL);
	assert(ir->type_count == 0 && ir->type_capacity == 0);
	/* Also prove that failure output remains safe to clear by its caller. */
	asn1typed_module_clear(ir);
}

static void
check_visible_string_size(void) {
	const char unsupported[] = "BadVisibleSize DEFINITIONS ::= BEGIN\n"
		"Bad ::= VisibleString (SIZE(1))\nEND\n";
	asn1typed_module_t ir = {0};
	asn1p_t *tree = asn1p_parse_file(T6_FIXTURE, A1P_NOFLAGS);
	char error[256] = {0};
	asn1typed_type_t *type;
	assert(tree != NULL);
	assert(asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	if(asn1typed_extract_module(tree, "VisibleStringSize", &ir,
		error, sizeof(error)) != 0) {
		fprintf(stderr, "VisibleStringSize extraction: %s\n", error);
		assert(0);
	}
	asn1p_delete(tree);
	type = find_type(&ir, "ClosedVisible");
	assert(type && type->kind == ASN1TYPED_TYPE_PRIMITIVE);
	assert(type->primitive_kind == ASN1TYPED_PRIMITIVE_VISIBLE_STRING);
	assert(type->size_constraint.has_size_constraint);
	assert(type->size_constraint.lower_bound == 1);
	assert(type->size_constraint.upper_bound == 150);
	assert(!type->size_constraint.is_extensible);
	assert(!type->value_range.has_value_range);
	type = find_type(&ir, "OpenVisible");
	assert(type && type->kind == ASN1TYPED_TYPE_PRIMITIVE);
	assert(type->primitive_kind == ASN1TYPED_PRIMITIVE_VISIBLE_STRING);
	assert(type->size_constraint.has_size_constraint);
	assert(type->size_constraint.lower_bound == 1);
	assert(type->size_constraint.upper_bound == 150);
	assert(type->size_constraint.is_extensible);
	assert(!type->value_range.has_value_range);
	type = find_type(&ir, "PlainVisible");
	assert(type && type->kind == ASN1TYPED_TYPE_PRIMITIVE);
	assert(type->primitive_kind == ASN1TYPED_PRIMITIVE_VISIBLE_STRING);
	assert(!type->size_constraint.has_size_constraint);
	assert(type->size_constraint.lower_bound == 0);
	assert(type->size_constraint.upper_bound == 0);
	assert(!type->value_range.has_value_range);
	asn1typed_module_clear(&ir);

	tree = asn1p_parse_buffer(unsupported, -1, "bad-visible-size.asn", 1,
		A1P_NOFLAGS);
	assert(tree != NULL);
	assert(asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	assert(asn1typed_extract_module(tree, "BadVisibleSize", &ir,
		error, sizeof(error)) != 0);
	assert(error[0] != '\0');
	assert_ir_cleared(&ir);
	asn1typed_module_clear(&ir);
	asn1typed_module_clear(&ir);
	asn1p_delete(tree);
	puts("T2 VisibleString bounded SIZE ownership: PASS");
}

static void
check_integer_value_range(void) {
	static const char additions[] =
		"IntegerRangeAddition DEFINITIONS ::= BEGIN\n"
		"Bad ::= INTEGER (0..10, ..., 11..20)\nEND\n";
	static const char inline_range[] =
		"InlineIntegerRange DEFINITIONS ::= BEGIN\n"
		"Required ::= SEQUENCE { value INTEGER (0..10) }\n"
		"Optional ::= SEQUENCE { value INTEGER (0..4095) OPTIONAL }\nEND\n";
	static const char inline_extensible[] =
		"InlineIntegerExtensible DEFINITIONS ::= BEGIN\n"
		"PeriodicTime ::= SEQUENCE { periodicTime INTEGER (1..3600, ...) OPTIONAL }\nEND\n";
	static const char inline_compound[] =
		"InlineIntegerCompound DEFINITIONS ::= BEGIN\n"
		"Bad ::= SEQUENCE { value INTEGER (0..10 ^ 20..30) }\nEND\n";
	asn1typed_module_t ir = {0};
	asn1typed_type_t *plain, *bounded, *extensible_bounded;
	asn1p_t *tree = asn1p_parse_file(T7_FIXTURE, A1P_NOFLAGS);
	char error[256] = {0};
	assert(tree != NULL);
	assert(asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	if(asn1typed_extract_module(tree, "IntegerValueRange", &ir,
		error, sizeof(error))) {
		fprintf(stderr, "IntegerValueRange extraction: %s\n", error);
		assert(0);
	}
	asn1p_delete(tree);
	plain = find_type(&ir, "PlainInteger");
	assert(plain && plain->kind == ASN1TYPED_TYPE_PRIMITIVE);
	assert(plain->primitive_kind == ASN1TYPED_PRIMITIVE_INTEGER);
	assert(!plain->value_range.has_value_range);
	assert(!plain->value_range.lower_bound && !plain->value_range.upper_bound);
	assert(!plain->size_constraint.has_size_constraint);
	assert(!plain->size_constraint.lower_bound && !plain->size_constraint.upper_bound);
	bounded = find_type(&ir, "BoundedInteger");
	assert(bounded && bounded->kind == ASN1TYPED_TYPE_PRIMITIVE);
	assert(bounded->primitive_kind == ASN1TYPED_PRIMITIVE_INTEGER);
	assert(bounded->value_range.has_value_range);
	assert(bounded->value_range.lower_bound == 0);
	assert(bounded->value_range.upper_bound == 65535);
	assert(!bounded->value_range.is_extensible);
	assert(!bounded->size_constraint.has_size_constraint);
	assert(!bounded->size_constraint.lower_bound && !bounded->size_constraint.upper_bound);
	extensible_bounded = find_type(&ir, "ExtensibleBoundedInteger");
	assert(extensible_bounded && extensible_bounded->kind == ASN1TYPED_TYPE_PRIMITIVE);
	assert(extensible_bounded->value_range.has_value_range);
	assert(extensible_bounded->value_range.lower_bound == 0);
	assert(extensible_bounded->value_range.upper_bound == 65535);
	assert(extensible_bounded->value_range.is_extensible);
	asn1typed_module_clear(&ir);

	{
        tree = asn1p_parse_buffer(additions, -1, "integer-range-additions.asn", 1, A1P_NOFLAGS);
        assert(tree && asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
        assert(asn1typed_extract_module(tree, "IntegerRangeAddition", &ir, error, sizeof(error)) == 0);
        bounded = find_type(&ir, "Bad");
        assert(bounded && bounded->value_range.is_extensible && bounded->value_range.extension_addition_count == 1);
        asn1typed_module_clear(&ir); asn1p_delete(tree);
    }
	tree = asn1p_parse_buffer(inline_range, -1, "inline-integer-range.asn",
		1, A1P_NOFLAGS);
	assert(tree && asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	assert(asn1typed_extract_module(tree, "InlineIntegerRange", &ir,
		error, sizeof(error)) == 0);
	asn1p_delete(tree);
	{
		asn1typed_type_t *required = find_type(&ir, "Required");
		asn1typed_type_t *optional = find_type(&ir, "Optional");
		assert(required && required->field_count == 1);
		assert(required->fields[0].type.kind == ASN1TYPED_REF_PRIMITIVE);
		assert(required->fields[0].type.primitive_kind == ASN1TYPED_PRIMITIVE_INTEGER);
		assert(required->fields[0].presence == ASN1TYPED_PRESENCE_MANDATORY);
		assert(required->fields[0].value_range.has_value_range);
		assert(required->fields[0].value_range.lower_bound == 0);
		assert(required->fields[0].value_range.upper_bound == 10);
		assert(!required->fields[0].value_range.is_extensible);
		assert(!required->fields[0].size_constraint.has_size_constraint);
		assert(optional && optional->field_count == 1);
		assert(optional->fields[0].type.primitive_kind == ASN1TYPED_PRIMITIVE_INTEGER);
		assert(optional->fields[0].presence == ASN1TYPED_PRESENCE_OPTIONAL);
		assert(optional->fields[0].value_range.has_value_range);
		assert(optional->fields[0].value_range.lower_bound == 0);
		assert(optional->fields[0].value_range.upper_bound == 4095);
		assert(!optional->fields[0].value_range.is_extensible);
		assert(!optional->fields[0].size_constraint.has_size_constraint);
	}
	asn1typed_module_clear(&ir);
	asn1typed_module_clear(&ir);
	{
		tree = asn1p_parse_buffer(inline_extensible, -1,
			"inline-integer-extensible.asn", 1, A1P_NOFLAGS);
		assert(tree && asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
		assert(asn1typed_extract_module(tree, "InlineIntegerExtensible", &ir,
			error, sizeof(error)) == 0);
		asn1p_delete(tree);
		{
			asn1typed_type_t *periodic = find_type(&ir, "PeriodicTime");
			assert(periodic && periodic->field_count == 1);
			assert(periodic->fields[0].type.kind == ASN1TYPED_REF_PRIMITIVE);
			assert(periodic->fields[0].type.primitive_kind == ASN1TYPED_PRIMITIVE_INTEGER);
			assert(periodic->fields[0].presence == ASN1TYPED_PRESENCE_OPTIONAL);
			assert(periodic->fields[0].value_range.has_value_range);
			assert(periodic->fields[0].value_range.lower_bound == 1);
			assert(periodic->fields[0].value_range.upper_bound == 3600);
			assert(periodic->fields[0].value_range.is_extensible);
			assert(!periodic->fields[0].size_constraint.has_size_constraint);
		}
		asn1typed_module_clear(&ir);
		{
			const char *unsupported[] = { inline_compound };
			const char *names[] = { "InlineIntegerCompound" };
			size_t i;
			for(i = 0; i < sizeof(unsupported) / sizeof(unsupported[0]); i++) {
				tree = asn1p_parse_buffer(unsupported[i], -1, "inline-integer-bad.asn",
					1, A1P_NOFLAGS);
				assert(tree && asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
				assert(asn1typed_extract_module(tree, names[i], &ir,
						error, sizeof(error)) == -1);
				assert(strstr(error, "unsupported inline INTEGER constraint") != NULL);
				assert_ir_cleared(&ir);
				asn1typed_module_clear(&ir);
				asn1p_delete(tree);
			}
		}
	}
	puts("T2 declaration INTEGER ranges and T3 inline SEQUENCE-field INTEGER range ownership: PASS");
}

static void
assert_integer_intervals(const asn1typed_integer_value_range_t *range,
		const asn1typed_integer_interval_t *expected, size_t count,
		int extensible) {
	size_t i;
	assert(range && range->has_value_range && count > 0);
	assert(range->is_extensible == extensible);
	assert(range->lower_bound == expected[0].lower_bound);
	assert(range->upper_bound == expected[0].upper_bound);
	assert(range->tail_count == count - 1);
	assert((range->tail_count == 0) == (range->tail == NULL));
	for(i = 1; i < count; ++i) {
		assert(range->tail[i - 1].lower_bound == expected[i].lower_bound);
		assert(range->tail[i - 1].upper_bound == expected[i].upper_bound);
	}
}

static asn1p_expr_t *find_decl(asn1p_t *tree, const char *name);


/* Closed singleton roots use existing owned range metadata, not a new IR kind. */
static void
check_integer_singletons(void) {
    const char source[] =
        "Singleton DEFINITIONS AUTOMATIC TAGS ::= BEGIN\n"
        "Zero ::= INTEGER (0)\nFour ::= INTEGER (4)\nNegative ::= INTEGER (-7)\n"
        "Min ::= INTEGER (-9223372036854775808)\n"
        "Max ::= INTEGER (9223372036854775807)\n"
        "Unsigned ::= INTEGER (18446744073709551615)\n"
        "Alias ::= Four\n"
        "Fields ::= SEQUENCE { direct INTEGER (4), named Four, optional INTEGER (0) OPTIONAL }\n"
        "Pick ::= CHOICE { zero INTEGER (0), negative INTEGER (-7) }\nEND\n";
    const char *names[] = {"Zero", "Four", "Negative", "Min", "Max"};
    const intmax_t expected[] = {0, 4, -7, INTMAX_MIN, INTMAX_MAX};
    asn1typed_module_t ir = {0};
    char error[512] = {0};
    asn1p_t *tree = asn1p_parse_buffer(source, -1, "singletons.asn", 1, A1P_NOFLAGS);
    assert(tree && asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
    if(asn1typed_extract_module(tree, "Singleton", &ir, error, sizeof(error))) {
        fprintf(stderr, "singleton extraction: %s\n", error); assert(0);
    }
    /* The source SingleValue leaf remains intact after normalization. */
    asn1p_expr_t *decl = find_decl(tree, "Four");
    assert(decl->constraints->elements[0]->type == ACT_EL_VALUE);
    assert(decl->combined_constraints->elements[0]->type == ACT_EL_VALUE);
    asn1typed_module_t alias_graph = {0};
    assert(asn1typed_extract_root_graph(tree, "Singleton", "Alias", NULL, &alias_graph, error, sizeof(error)) == 0);
    asn1p_delete(tree);
    for(size_t i = 0; i < sizeof(names)/sizeof(names[0]); ++i) {
        asn1typed_type_t *t = find_type(&ir, names[i]);
        assert(t && t->value_range.has_value_range && !t->value_range.is_extensible);
        assert(!t->value_range.unsigned_bounds && !t->value_range.tail_count);
        assert(t->value_range.lower_bound == expected[i] && t->value_range.upper_bound == expected[i]);
    }
    asn1typed_type_t *u = find_type(&ir, "Unsigned"), *a = find_type(&alias_graph, "Alias");
    assert(u && u->value_range.unsigned_bounds && !u->value_range.is_extensible);
    assert(u->value_range.unsigned_lower_bound == UINT64_MAX && u->value_range.unsigned_upper_bound == UINT64_MAX);
    assert(a && a->value_range.lower_bound == 4 && a->value_range.upper_bound == 4);
    asn1typed_type_t *f = find_type(&ir, "Fields"), *c = find_type(&ir, "Pick");
    assert(f && f->field_count == 3 && f->fields[0].value_range.lower_bound == 4 && f->fields[0].value_range.upper_bound == 4);
    assert(f->fields[2].presence == ASN1TYPED_PRESENCE_OPTIONAL && f->fields[2].value_range.has_value_range);
    assert(c && c->alternative_count == 2 && c->alternatives[0].value_range.has_value_range);
    assert(c->alternatives[1].value_range.lower_bound == -7 && c->alternatives[1].value_range.upper_bound == -7);
    asn1typed_module_clear(&ir);
    asn1typed_module_clear(&alias_graph);

    const char *bad[] = {
        "Bad ::= INTEGER (4, ...)",
        "Bad ::= INTEGER (-9223372036854775809)",
        "Bad ::= INTEGER (18446744073709551616)",
        "Bad ::= SEQUENCE (SIZE (1..2)) OF INTEGER (4, ...)"
    };
    for(size_t i = 0; i < sizeof(bad)/sizeof(bad[0]); ++i) {
        char input[256];
        snprintf(input, sizeof(input), "RejectSingleton DEFINITIONS ::= BEGIN\n%s\nEND\n", bad[i]);
        tree = asn1p_parse_buffer(input, -1, "reject-singleton.asn", 1, A1P_NOFLAGS);
        assert(tree && asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
        assert(asn1typed_extract_module(tree, "RejectSingleton", &ir, error, sizeof(error)) == -1);
        assert(error[0]); assert_ir_cleared(&ir);
        asn1p_delete(tree);
    }
    /* Corrupt fixed leaves after parsing, so rejection reaches extraction. */
    for(size_t i = 0; i < 3; ++i) {
        tree = asn1p_parse_buffer(source, -1, "malformed-singleton.asn", 1, A1P_NOFLAGS);
        assert(tree && asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
        decl = find_decl(tree, "Four");
        asn1p_constraint_t *leaf = decl->combined_constraints->elements[0];
        assert(leaf->type == ACT_EL_VALUE);
        if(i == 0) { asn1p_value_t *saved = leaf->value; leaf->value = NULL;
            assert(asn1typed_extract_module(tree, "Singleton", &ir, error, sizeof(error)) == -1);
            leaf->value = saved;
        } else if(i == 1) { leaf->range_start = leaf->value;
            assert(asn1typed_extract_module(tree, "Singleton", &ir, error, sizeof(error)) == -1);
            leaf->range_start = NULL;
        } else { unsigned saved = leaf->el_size; leaf->el_size = 1;
            assert(asn1typed_extract_module(tree, "Singleton", &ir, error, sizeof(error)) == -1);
            leaf->el_size = saved;
        }
        assert(error[0]); assert_ir_cleared(&ir); asn1p_delete(tree);
    }
    puts("Closed singleton INTEGER signed/unsigned/alias/field/choice ownership and fail-closed forms: PASS");
}

static void
check_integer_permitted_value_sets(void) {
	static const char *unsupported[] = {
		"MalformedIntegerUnion DEFINITIONS ::= BEGIN\n"
		"Bad ::= INTEGER (1..10 | 20..30 ^ 40)\nEND\n",
		"IntegerMinMax DEFINITIONS ::= BEGIN\nBad ::= INTEGER (MIN..MAX)\nEND\n",
		"IntegerExcept DEFINITIONS ::= BEGIN\nBad ::= INTEGER (1..10 EXCEPT 5)\nEND\n",
		"IntegerNestedCompound DEFINITIONS ::= BEGIN\n"
		"Bad ::= INTEGER ((1..10 ^ 20..30) | 40)\nEND\n",
		"IntegerTooWide DEFINITIONS ::= BEGIN\n"
		"Bad ::= INTEGER (1 | 9223372036854775808)\nEND\n",
		"IntegerNonIntegerTerm DEFINITIONS ::= BEGIN\n"
		"Bad ::= INTEGER (1 | \"x\")\nEND\n",
		"IntegerExtensibleSingle DEFINITIONS ::= BEGIN\nBad ::= INTEGER (7, ...)\nEND\n"
	};
	static const asn1typed_integer_interval_t range_and_singles[] = {
		{ 1, 30 }, { 40, 40 }, { 50, 50 }
	};
	static const asn1typed_integer_interval_t multiple_singles[] = {
		{ 1, 1 }, { 3, 3 }, { 5, 5 }
	};
	static const asn1typed_integer_interval_t merged_ranges[] = { { 1, 21 } };
	static const asn1typed_integer_interval_t expected_activity_period[] = {
		{ 1, 30 }, { 40, 40 }, { 50, 50 }, { 60, 60 }, { 80, 80 },
		{ 100, 100 }, { 120, 120 }, { 150, 150 }, { 180, 181 }
	};
	asn1typed_module_t ir = {0}, copied = {0};
	asn1typed_type_t *type, *owner, *copy_owner;
	asn1p_t *tree;
	char error[256] = {0};

	tree = asn1p_parse_file(T8_FIXTURE, A1P_NOFLAGS);
	assert(tree && asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	if(asn1typed_extract_module(tree, "IntegerPermittedSet", &ir,
		error, sizeof(error))) {
		fprintf(stderr, "IntegerPermittedSet extraction: %s\n", error);
		assert(0);
	}
	asn1p_delete(tree);
	type = find_type(&ir, "RangeAndSingles");
	assert_integer_intervals(&type->value_range, range_and_singles,
		sizeof(range_and_singles) / sizeof(range_and_singles[0]), 1);
	type = find_type(&ir, "MultipleSingles");
	assert_integer_intervals(&type->value_range, multiple_singles,
		sizeof(multiple_singles) / sizeof(multiple_singles[0]), 0);
	type = find_type(&ir, "MergedRanges");
	assert_integer_intervals(&type->value_range, merged_ranges,
		sizeof(merged_ranges) / sizeof(merged_ranges[0]), 0);
	type = find_type(&ir, "ExpectedActivityPeriod");
	assert_integer_intervals(&type->value_range, expected_activity_period,
		sizeof(expected_activity_period) /
			sizeof(expected_activity_period[0]), 1);
	owner = find_type(&ir, "FieldOwner");
	assert(owner && owner->field_count == 1);
	assert_integer_intervals(&owner->fields[0].value_range, range_and_singles,
		sizeof(range_and_singles) / sizeof(range_and_singles[0]), 1);

	/* Field copy owns its tail independently of both the parser tree and source IR. */
	assert(asn1typed_module_init(&copied, "Copied", "copy.asn", 1) == 0);
	assert(asn1typed_module_add_type(&copied, "CopyOwner",
		ASN1TYPED_TYPE_SEQUENCE, "copy.asn", 1, &copy_owner) == 0);
	assert(asn1typed_type_add_field_copy(copy_owner, &owner->fields[0]) == 0);
	assert(copy_owner->fields[0].value_range.tail !=
		owner->fields[0].value_range.tail);
	asn1typed_module_clear(&ir);
	assert_integer_intervals(&copy_owner->fields[0].value_range,
		range_and_singles,
		sizeof(range_and_singles) / sizeof(range_and_singles[0]), 1);
	asn1typed_module_clear(&copied);
	asn1typed_module_clear(&copied);

	/* This malformed union must reach extraction and fail after collecting
	 * the valid first range, without publishing partial metadata. */
	{
		size_t i;
		static const char *module_names[] = {
			"MalformedIntegerUnion", "IntegerMinMax", "IntegerExcept",
			"IntegerNestedCompound", "IntegerTooWide",
			"IntegerNonIntegerTerm", "IntegerExtensibleSingle"
		};
		tree = asn1p_parse_buffer(unsupported[0], -1,
			"malformed-integer-union.asn", 1, A1P_NOFLAGS);
		assert(tree && asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
		assert(asn1typed_extract_module(tree, module_names[0], &ir,
			error, sizeof(error)) == -1);
		assert(error[0] != '\0');
		assert_ir_cleared(&ir);
		asn1p_delete(tree);
		asn1typed_module_clear(&ir);
		for(i = 1; i < sizeof(unsupported) / sizeof(unsupported[0]); ++i) {
			tree = asn1p_parse_buffer(unsupported[i], -1,
				"unsupported-integer-permitted-set.asn", 1, A1P_NOFLAGS);
			if(tree && asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0) {
				assert(asn1typed_extract_module(tree, module_names[i], &ir,
					error, sizeof(error)) == -1);
				assert(error[0] != '\0');
				assert_ir_cleared(&ir);
			}
			asn1p_delete(tree);
			asn1typed_module_clear(&ir);
		}
	}
	/* These parser-valid inputs are mutated only after fixing so malformed
	 * extension-marker shapes reach INTEGER permitted-set extraction. */
	{
		static const char *marker_fixtures[] = {
			"IntegerMarkerInUnion DEFINITIONS ::= BEGIN\n"
			"Bad ::= INTEGER (1..10 | 20..30)\nEND\n",
			"IntegerMultipleMarkers DEFINITIONS ::= BEGIN\n"
			"Bad ::= INTEGER (1..10, ...)\nEND\n"
		};
		static const char *marker_modules[] = {
			"IntegerMarkerInUnion", "IntegerMultipleMarkers"
		};
		static const char *marker_shapes[] = {
			"append ACT_EL_EXT to the fixed ACT_CA_UNI terms",
			"append a second ACT_EL_EXT to the fixed extensible ACT_CA_CSV list"
		};
		size_t i;
		for(i = 0; i < 2; ++i) {
			asn1p_expr_t *decl;
			asn1p_constraint_t *set, *list, *target, *marker;
			tree = asn1p_parse_buffer(marker_fixtures[i], -1,
				"integer-marker-mutation.asn", 1, A1P_NOFLAGS);
			assert(tree != NULL);
			assert(asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
			decl = find_decl(tree, "Bad");
			set = decl ? (decl->combined_constraints ?
				decl->combined_constraints : decl->constraints) : NULL;
			assert(decl && set && set->el_count == 1);
			list = set->elements[0];
			if(i == 0) {
				assert(list->type == ACT_CA_UNI && list->el_count == 2);
				target = list;
			} else {
				assert(list->type == ACT_CA_CSV && list->el_count == 2);
				target = list;
			}
			marker = asn1p_constraint_new(1, TQ_FIRST(&tree->modules));
			assert(marker);
			marker->type = ACT_EL_EXT;
			assert(asn1p_constraint_insert(target, marker) == 0);
			memset(error, 0, sizeof(error));
			if(asn1typed_extract_module(tree, marker_modules[i], &ir,
					error, sizeof(error)) != -1) {
				fprintf(stderr, "%s unexpectedly extracted (%s)\n",
					marker_shapes[i], error);
				assert(0);
			}
			assert(error[0] != '\0');
			assert_ir_cleared(&ir);
			asn1typed_module_clear(&ir);
			asn1p_delete(tree);
		}
	}
	puts("T8 bounded INTEGER permitted sets, canonicalization, ownership, and fail-closed extraction: PASS");
}

static asn1p_expr_t *
find_decl(asn1p_t *tree, const char *name) {
	asn1p_module_t *module = TQ_FIRST(&tree->modules);
	asn1p_expr_t *decl;
	assert(module);
	for(decl = TQ_FIRST(&module->members); decl;
		decl = TQ_NEXT(decl, next))
		if(decl->Identifier && !strcmp(decl->Identifier, name)) return decl;
	return NULL;
}

static void
check_inline_enumerated_fields(void) {
	static const char fixture[] =
		"InlineEnumField DEFINITIONS ::= BEGIN\n"
		"Required ::= SEQUENCE { flag ENUMERATED { true, ... } }\n"
		"Optional ::= SEQUENCE { mode ENUMERATED { periodically, ondemand, ... } OPTIONAL }\n"
		"Addition ::= SEQUENCE { mode ENUMERATED { alpha, beta, ..., gamma } }\n"
		"END\n";
	static const char malformed_fixture[] =
		"InlineEnumMalformed DEFINITIONS ::= BEGIN\n"
		"Bad ::= SEQUENCE { mode ENUMERATED { alpha, beta, ..., gamma } }\n"
		"END\n";
	const char *negative_names[] = { "second-marker", "marker-before-root", "bad-addition" };
	asn1typed_module_t ir = {0};
	asn1p_t *tree = asn1p_parse_buffer(fixture, -1, "inline-enum-field.asn",
		1, A1P_NOFLAGS);
	char error[256] = {0};
	asn1typed_type_t *required, *optional, *addition;
	assert(tree && asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	assert(asn1typed_extract_module(tree, "InlineEnumField", &ir,
		error, sizeof(error)) == 0);
	asn1p_delete(tree);
	required = find_type(&ir, "Required");
	optional = find_type(&ir, "Optional");
	addition = find_type(&ir, "Addition");
	assert(required && required->field_count == 1);
	assert(required->fields[0].presence == ASN1TYPED_PRESENCE_MANDATORY);
	assert(required->fields[0].inline_enumerated);
	assert(required->fields[0].inline_enumerated->kind == ASN1TYPED_TYPE_ENUMERATED);
	assert(required->fields[0].inline_enumerated->is_extensible);
	assert(required->fields[0].inline_enumerated->enum_item_count == 1);
	assert(!strcmp(required->fields[0].inline_enumerated->enum_items[0].source_name, "true"));
	assert(!required->fields[0].inline_enumerated->enum_items[0].is_extension_addition);
	assert(!required->fields[0].size_constraint.has_size_constraint);
	assert(!required->fields[0].value_range.has_value_range);
	assert(optional && optional->field_count == 1);
	assert(optional->fields[0].presence == ASN1TYPED_PRESENCE_OPTIONAL);
	assert(optional->fields[0].inline_enumerated &&
		optional->fields[0].inline_enumerated->enum_item_count == 2);
	assert(!strcmp(optional->fields[0].inline_enumerated->enum_items[0].source_name, "periodically"));
	assert(!strcmp(optional->fields[0].inline_enumerated->enum_items[1].source_name, "ondemand"));
	assert(optional->fields[0].inline_enumerated->is_extensible);
	assert(!optional->fields[0].size_constraint.has_size_constraint);
	assert(!optional->fields[0].value_range.has_value_range);
	assert(addition && addition->fields[0].inline_enumerated);
	assert(addition->fields[0].type_semantics ==
		ASN1TYPED_FIELD_INLINE_ENUMERATED);
	assert(addition->fields[0].type.kind == ASN1TYPED_REF_NAMED &&
		!addition->fields[0].type.module &&
		!addition->fields[0].type.source_name);
	assert(addition->fields[0].inline_enumerated->enum_item_count == 3);
	assert(!strcmp(addition->fields[0].inline_enumerated->enum_items[0].source_name, "alpha"));
	assert(!strcmp(addition->fields[0].inline_enumerated->enum_items[1].source_name, "beta"));
	assert(!strcmp(addition->fields[0].inline_enumerated->enum_items[2].source_name, "gamma"));
	assert(!addition->fields[0].inline_enumerated->enum_items[0].is_extension_addition);
	assert(!addition->fields[0].inline_enumerated->enum_items[1].is_extension_addition);
	assert(addition->fields[0].inline_enumerated->enum_items[2].is_extension_addition);
	assert(addition->fields[0].inline_enumerated->is_extensible);
	{
		asn1typed_type_t copy = {0};
		size_t i;
		copy.kind = ASN1TYPED_TYPE_SEQUENCE;
		for(i = 0; i < 6; ++i)
			assert(asn1typed_type_add_field_copy(&copy, &addition->fields[0]) == 0);
		assert(copy.field_count == 6);
		assert(copy.fields[0].inline_enumerated != addition->fields[0].inline_enumerated);
		assert(copy.fields[0].inline_enumerated->enum_items !=
			addition->fields[0].inline_enumerated->enum_items);
		assert(!strcmp(copy.fields[0].inline_enumerated->enum_items[2].source_name, "gamma"));
		asn1typed_type_clear(&copy);
		asn1typed_type_clear(&copy);
	}
	asn1typed_module_clear(&ir);
	asn1typed_module_clear(&ir);
	{
		size_t i;
		for(i = 0; i < sizeof(negative_names) / sizeof(negative_names[0]); ++i) {
			tree = asn1p_parse_buffer(malformed_fixture, -1,
				"inline-enum-malformed.asn", 1, A1P_NOFLAGS);
			assert(tree && asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
			{
				asn1p_expr_t *decl = find_decl(tree, "Bad");
				asn1p_expr_t *field, *first, *second, *third, *fourth;
				assert(decl);
				field = TQ_FIRST(&decl->members);
				assert(field && field->expr_type == ASN_BASIC_ENUMERATED);
				first = TQ_FIRST(&field->members);
				second = first ? TQ_NEXT(first, next) : NULL;
				third = second ? TQ_NEXT(second, next) : NULL;
				fourth = third ? TQ_NEXT(third, next) : NULL;
				assert(first && second && third && fourth);
				if(i == 0) fourth->expr_type = A1TC_EXTENSIBLE;
				else if(i == 1) first->expr_type = A1TC_EXTENSIBLE;
				else fourth->meta_type = AMT_TYPE;
			}
			assert(asn1typed_extract_module(tree, "InlineEnumMalformed", &ir,
				error, sizeof(error)) != 0);
			assert(error[0] && ir.types == NULL);
			if(i < 2)
				assert(strstr(error, "extension marker placement") != NULL);
			else
				assert(strstr(error, "invalid ENUMERATED item") != NULL);
			assert_ir_cleared(&ir);
			asn1p_delete(tree);
		}
	}
	puts("T5 SEQUENCE-field inline ENUMERATED ownership and Family-A additions: PASS");
}

static void
check_opaque_contents_compatibility(void) {
	static const char supported[] = "OpaqueContents DEFINITIONS ::= BEGIN\n"
		"Required ::= SEQUENCE { payload OCTET STRING (CONTAINING INTEGER) }\n"
		"Optional ::= SEQUENCE { payload OCTET STRING (CONTAINING INTEGER) OPTIONAL }\n"
		"END\n";
	static const char unsupported[] = "UnsupportedOctetSizeUnion DEFINITIONS ::= BEGIN\n"
		"Bad ::= SEQUENCE { payload OCTET STRING (SIZE(1 | 3)) }\nEND\n";
	static const char compound[] = "CompoundContents DEFINITIONS ::= BEGIN\n"
		"Bad ::= SEQUENCE { payload OCTET STRING (CONTAINING INTEGER) }\nEND\n";
	asn1typed_module_t ir = {0};
	asn1typed_type_t *required, *optional;
	asn1p_t *tree = asn1p_parse_buffer(supported, -1, "opaque-contents.asn",
		1, A1P_NOFLAGS);
	char error[256] = {0};
	assert(tree && asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	assert(asn1typed_extract_module(tree, "OpaqueContents", &ir,
		error, sizeof(error)) == 0);
	asn1p_delete(tree);
	required = find_type(&ir, "Required");
	optional = find_type(&ir, "Optional");
	assert(required && required->field_count == 1);
	assert(required->fields[0].type.kind == ASN1TYPED_REF_PRIMITIVE);
	assert(required->fields[0].type.primitive_kind == ASN1TYPED_PRIMITIVE_OCTET_STRING);
	assert(required->fields[0].presence == ASN1TYPED_PRESENCE_MANDATORY);
	assert(!required->fields[0].size_constraint.has_size_constraint);
	assert(!required->fields[0].value_range.has_value_range);
	assert(optional && optional->field_count == 1);
	assert(optional->fields[0].type.primitive_kind == ASN1TYPED_PRIMITIVE_OCTET_STRING);
	assert(optional->fields[0].presence == ASN1TYPED_PRESENCE_OPTIONAL);
	assert(!optional->fields[0].size_constraint.has_size_constraint);
	assert(!optional->fields[0].value_range.has_value_range);
	assert(optional->fields[0].source_name &&
		!strcmp(optional->fields[0].source_name, "payload"));
	asn1typed_module_clear(&ir);
	tree = asn1p_parse_buffer(unsupported, -1, "unsupported-octet-size-union.asn",
		1, A1P_NOFLAGS);
	assert(tree && asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	assert(asn1typed_extract_module(tree, "UnsupportedOctetSizeUnion", &ir,
		error, sizeof(error)) != 0);
	assert(strstr(error, "inline constrained type is unsupported") != NULL);
	assert(ir.types == NULL);
	asn1p_delete(tree);
	tree = asn1p_parse_buffer(compound, -1, "compound-contents.asn",
		1, A1P_NOFLAGS);
	assert(tree && asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	{
		asn1p_module_t *module = TQ_FIRST(&tree->modules);
		asn1p_expr_t *decl, *field;
		assert(module);
		for(decl = TQ_FIRST(&module->members); decl;
			decl = TQ_NEXT(decl, next))
			if(decl->Identifier && !strcmp(decl->Identifier, "Bad")) break;
		assert(decl);
		field = TQ_FIRST(&decl->members);
		assert(field && field->constraints && field->constraints->el_count == 1);
		/* Model an extra unsupported sibling in the fixed tree; extractor must
		 * reject the whole shape rather than finding ContentsConstraint inside. */
		field->constraints->el_count = 2;
		assert(asn1typed_extract_module(tree, "CompoundContents", &ir,
			error, sizeof(error)) != 0);
		field->constraints->el_count = 1;
	}
	assert(strstr(error, "inline constrained type is unsupported") != NULL);
	assert(ir.types == NULL);
	asn1p_delete(tree);
	asn1typed_module_clear(&ir);
	asn1typed_module_clear(&ir);
	puts("T4 opaque OCTET STRING ContentsConstraint compatibility and fail-closed boundary: PASS");
}

static void
check_octet_string_size(void) {
	static const char source[] = "OctetStringSize DEFINITIONS ::= BEGIN\n"
		"PlainOctets ::= OCTET STRING\n"
		"FixedOctets ::= OCTET STRING (SIZE(3))\nEND\n";
	static const char unsupported[] = "UnsupportedOctetSize DEFINITIONS ::= BEGIN\n"
		"Bad ::= OCTET STRING (SIZE(1 | 3))\nEND\n";
	asn1typed_module_t ir = {0};
	asn1p_t *tree = asn1p_parse_buffer(source, -1, "octet-string-size.asn",
		1, A1P_NOFLAGS);
	asn1typed_type_t *plain, *fixed;
	char error[256] = {0};
	assert(tree && asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	assert(asn1typed_extract_module(tree, "OctetStringSize", &ir,
		error, sizeof(error)) == 0);
	asn1p_delete(tree);
	plain = find_type(&ir, "PlainOctets");
	assert(plain && plain->kind == ASN1TYPED_TYPE_PRIMITIVE);
	assert(plain->primitive_kind == ASN1TYPED_PRIMITIVE_OCTET_STRING);
	assert(!plain->size_constraint.has_size_constraint);
	assert(!plain->value_range.has_value_range);
	fixed = find_type(&ir, "FixedOctets");
	assert(fixed && fixed->kind == ASN1TYPED_TYPE_PRIMITIVE);
	assert(fixed->primitive_kind == ASN1TYPED_PRIMITIVE_OCTET_STRING);
	assert(fixed->size_constraint.has_size_constraint);
	assert(fixed->size_constraint.lower_bound == 3);
	assert(fixed->size_constraint.upper_bound == 3);
	assert(!fixed->size_constraint.is_extensible);
	assert(!fixed->value_range.has_value_range);
	asn1typed_module_clear(&ir);
	tree = asn1p_parse_buffer(unsupported, -1, "unsupported-octet-size.asn",
		1, A1P_NOFLAGS);
	assert(tree && asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	assert(asn1typed_extract_module(tree, "UnsupportedOctetSize", &ir,
		error, sizeof(error)) == -1);
	assert(strstr(error, "unsupported or unrepresentable primitive constraint"));
	assert_ir_cleared(&ir);
	asn1p_delete(tree);
	puts("T8 OCTET STRING exact SIZE ownership: PASS (parser tree destroyed)");
}

static void
check_extensible_exact_size(void) {
	static const char source[] = "ExtensibleExactSize DEFINITIONS ::= BEGIN\n"
		"Exact ::= BIT STRING (SIZE(8))\n"
		"Exact8Ext ::= BIT STRING (SIZE(8, ...))\n"
		"Exact16Ext ::= BIT STRING (SIZE(16, ...))\n"
		"ClosedRange ::= BIT STRING (SIZE(2..9))\n"
		"OpenRange ::= BIT STRING (SIZE(2..9, ...))\nEND\n";
	static const char named[] = "NamedBitSize DEFINITIONS ::= BEGIN\n"
		"Bad ::= BIT STRING { a(0) } (SIZE(8..9, ...))\nEND\n";
	static const char post_marker[] = "PostMarkerSize DEFINITIONS ::= BEGIN\n"
		"Bad ::= BIT STRING (SIZE(8, ..., 10))\nEND\n";
	asn1typed_module_t ir = {0};
	asn1typed_type_t *type;
	asn1p_t *tree = asn1p_parse_buffer(source, -1, "extensible-exact-size.asn",
		1, A1P_NOFLAGS);
	char error[256] = {0};
	assert(tree && asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	assert(asn1typed_extract_module(tree, "ExtensibleExactSize", &ir,
		error, sizeof(error)) == 0);
	asn1p_delete(tree);
	type = find_type(&ir, "Exact");
	assert(type && type->size_constraint.has_size_constraint);
	assert(type->size_constraint.lower_bound == 8 && type->size_constraint.upper_bound == 8);
	assert(!type->size_constraint.is_extensible);
	type = find_type(&ir, "Exact8Ext");
	assert(type && type->size_constraint.has_size_constraint);
	assert(type->size_constraint.lower_bound == 8 && type->size_constraint.upper_bound == 8);
	assert(type->size_constraint.is_extensible);
	type = find_type(&ir, "Exact16Ext");
	assert(type && type->size_constraint.has_size_constraint);
	assert(type->size_constraint.lower_bound == 16 && type->size_constraint.upper_bound == 16);
	assert(type->size_constraint.is_extensible);
	type = find_type(&ir, "ClosedRange");
	assert(type && type->size_constraint.lower_bound == 2 && type->size_constraint.upper_bound == 9);
	assert(!type->size_constraint.is_extensible);
	type = find_type(&ir, "OpenRange");
	assert(type && type->size_constraint.lower_bound == 2 && type->size_constraint.upper_bound == 9);
	assert(type->size_constraint.is_extensible);
	asn1typed_module_clear(&ir);

	tree = asn1p_parse_buffer(named, -1, "named-bit-size.asn", 1, A1P_NOFLAGS);
	assert(tree && asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	assert(asn1typed_extract_module(tree, "NamedBitSize", &ir,
		error, sizeof(error)) != 0);
	assert_ir_cleared(&ir);
	asn1p_delete(tree);

	tree = asn1p_parse_buffer(post_marker, -1, "post-marker-size.asn", 1,
		A1P_NOFLAGS);
	assert(tree && asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	assert(asn1typed_extract_module(tree, "PostMarkerSize", &ir,
		error, sizeof(error)) == 0);
	asn1p_delete(tree);
	type = find_type(&ir, "Bad");
	assert(type && type->size_constraint.is_extensible && type->size_constraint.has_extension_addition);
	assert(type->size_constraint.lower_bound == 8 && type->size_constraint.upper_bound == 8);
	assert(type->size_constraint.extension_lower_bound == 10 && type->size_constraint.extension_upper_bound == 10);
	asn1typed_module_clear(&ir);
	puts("T9 extensible exact SIZE and fail-closed boundaries: PASS (parser tree destroyed)");
}

static void
expect_inline_constraint_rejected(const char *source, const char *module_name) {
	asn1typed_module_t ir = {0};
	char error[256] = {0};
	asn1p_t *tree = asn1p_parse_buffer(source, -1, "inline-size.asn", 1,
		A1P_NOFLAGS);
	assert(tree != NULL);
	assert(asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	assert(asn1typed_extract_module(tree, module_name, &ir,
		error, sizeof(error)) != 0);
	assert(strstr(error, "inline constrained type is unsupported") != NULL);
	assert_ir_cleared(&ir);
	asn1typed_module_clear(&ir);
	asn1typed_module_clear(&ir);
	asn1p_delete(tree);
}

static void
check_inline_visible_constraints(void) {
	const char *choice_bad = "InlineChoiceBad DEFINITIONS ::= BEGIN\n"
		"Bad ::= CHOICE { a BIT STRING (SIZE(1 | 3)) }\nEND\n";
	const char *sequence_of_bad = "InlineListBad DEFINITIONS ::= BEGIN\n"
		"Bad ::= SEQUENCE OF VisibleString (SIZE(1..10))\nEND\n";
	const char *unconstrained = "InlineVisibleGood DEFINITIONS ::= BEGIN\n"
		"S ::= SEQUENCE { a VisibleString }\n"
		"C ::= CHOICE { a VisibleString }\nEND\n";
	asn1typed_module_t ir = {0};
	asn1typed_type_t *type;
	asn1p_t *tree;
	char error[256] = {0};
	expect_inline_constraint_rejected(choice_bad, "InlineChoiceBad");
	expect_inline_constraint_rejected(sequence_of_bad, "InlineListBad");
	tree = asn1p_parse_buffer(unconstrained, -1, "inline-visible.asn", 1,
		A1P_NOFLAGS);
	assert(tree != NULL);
	assert(asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	assert(asn1typed_extract_module(tree, "InlineVisibleGood", &ir,
		error, sizeof(error)) == 0);
	asn1p_delete(tree);
	type = find_type(&ir, "S");
	assert(type && type->field_count == 1);
	assert(type->fields[0].type.kind == ASN1TYPED_REF_PRIMITIVE);
	assert(type->fields[0].type.primitive_kind ==
		ASN1TYPED_PRIMITIVE_VISIBLE_STRING);
	type = find_type(&ir, "C");
	assert(type && type->alternative_count == 1);
	assert(type->alternatives[0].type_ref.kind == ASN1TYPED_REF_PRIMITIVE);
	assert(type->alternatives[0].type_ref.primitive_kind ==
		ASN1TYPED_PRIMITIVE_VISIBLE_STRING);
	assert(!type->alternatives[0].value_range.has_value_range);
	asn1typed_module_clear(&ir);
	puts("T2 unsupported CHOICE and SEQUENCE OF inline constraints fail-closed: PASS");
}

static void
check_inline_bit_string_choice_size(void) {
	static const char source[] = "BitStringChoiceSize DEFINITIONS AUTOMATIC TAGS ::= BEGIN\n"
		"C ::= CHOICE { plain BIT STRING, sized BIT STRING (SIZE(22..32)), exact BIT STRING (SIZE(20)) }\n"
		"END\n";
	static const char unsupported[] = "UnsupportedBitStringChoiceSize DEFINITIONS AUTOMATIC TAGS ::= BEGIN\n"
		"C ::= CHOICE { x BIT STRING (SIZE(1 | 3)) }\nEND\n";
	asn1typed_module_t ir = {0};
	asn1typed_type_t *choice;
	asn1p_t *tree = asn1p_parse_buffer(source, -1, "bit-string-choice-size.asn",
		1, A1P_NOFLAGS);
	char error[256] = {0};
	assert(tree && asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	assert(asn1typed_extract_module(tree, "BitStringChoiceSize", &ir,
		error, sizeof(error)) == 0);
	asn1p_delete(tree);
	choice = find_type(&ir, "C");
	assert(choice && choice->alternative_count == 3);
	assert(!strcmp(choice->alternatives[0].source_name, "plain"));
	assert(choice->alternatives[0].type_ref.kind == ASN1TYPED_REF_PRIMITIVE);
	assert(choice->alternatives[0].type_ref.primitive_kind ==
		ASN1TYPED_PRIMITIVE_BIT_STRING);
	assert(!choice->alternatives[0].size_constraint.has_size_constraint);
	assert(!strcmp(choice->alternatives[1].source_name, "sized"));
	assert(choice->alternatives[1].type_ref.kind == ASN1TYPED_REF_PRIMITIVE);
	assert(choice->alternatives[1].type_ref.primitive_kind ==
		ASN1TYPED_PRIMITIVE_BIT_STRING);
	assert(choice->alternatives[1].size_constraint.has_size_constraint);
	assert(choice->alternatives[1].size_constraint.lower_bound == 22);
	assert(choice->alternatives[1].size_constraint.upper_bound == 32);
	assert(!choice->alternatives[1].size_constraint.is_extensible);
	assert(!strcmp(choice->alternatives[2].source_name, "exact"));
	assert(choice->alternatives[2].type_ref.kind == ASN1TYPED_REF_PRIMITIVE);
	assert(choice->alternatives[2].type_ref.primitive_kind ==
		ASN1TYPED_PRIMITIVE_BIT_STRING);
	assert(choice->alternatives[2].size_constraint.has_size_constraint);
	assert(choice->alternatives[2].size_constraint.lower_bound == 20);
	assert(choice->alternatives[2].size_constraint.upper_bound == 20);
	assert(!choice->alternatives[2].size_constraint.is_extensible);
	assert(choice->alternatives[0].location.file &&
		choice->alternatives[1].location.file &&
		choice->alternatives[2].location.file);
	asn1typed_module_clear(&ir);
	asn1typed_module_clear(&ir);
	tree = asn1p_parse_buffer(unsupported, -1,
		"unsupported-bit-string-choice-size.asn", 1, A1P_NOFLAGS);
	assert(tree && asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	assert(asn1typed_extract_module(tree, "UnsupportedBitStringChoiceSize",
		&ir, error, sizeof(error)) == -1);
	assert(error[0] != '\0');
	assert_ir_cleared(&ir);
	asn1typed_module_clear(&ir);
	asn1p_delete(tree);
	puts("BIT STRING CHOICE alternative SIZE ownership: PASS (parser tree destroyed)");
}

static void
check_inline_integer_choice_ranges(void) {
	static const char source[] =
		"InlineIntegerChoice DEFINITIONS AUTOMATIC TAGS ::= BEGIN\n"
		"ExtensionClass ::= CLASS { &id INTEGER }\n"
		"ExtensionSet ExtensionClass ::= { { &id 1 } }\n"
		"ParameterizedContainer { ExtensionClass : Items } ::= CHOICE { selected BOOLEAN }\n"
		"C ::= CHOICE {\n"
		"  firstValue INTEGER (1..40000000, ...),\n"
		"  secondValue INTEGER (32..47, ...),\n"
		"  choice-Extensions ParameterizedContainer {{ExtensionSet}}\n"
		"}\nEND\n";
	static const char unsupported[] =
		"InlineIntegerChoiceBad DEFINITIONS ::= BEGIN\n"
		"C ::= CHOICE { bad INTEGER (0..10 ^ 20..30) }\nEND\n";
	asn1typed_module_t ir = {0};
	asn1typed_type_t *choice;
	asn1p_t *tree;
	char error[256] = {0};

	tree = asn1p_parse_buffer(source, -1, "inline-integer-choice.asn", 1,
		A1P_NOFLAGS);
	assert(tree && asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	assert(asn1typed_extract_module(tree, "InlineIntegerChoice", &ir,
		error, sizeof(error)) == 0);
	asn1p_delete(tree);
	choice = find_type(&ir, "C");
	assert(choice && choice->kind == ASN1TYPED_TYPE_CHOICE);
	assert(choice->alternative_count == 3);
	assert(!strcmp(choice->alternatives[0].source_name, "firstValue"));
	assert(choice->alternatives[0].type_ref.kind == ASN1TYPED_REF_PRIMITIVE);
	assert(choice->alternatives[0].type_ref.primitive_kind ==
		ASN1TYPED_PRIMITIVE_INTEGER);
	assert(choice->alternatives[0].value_range.has_value_range);
	assert(choice->alternatives[0].value_range.lower_bound == 1);
	assert(choice->alternatives[0].value_range.upper_bound == 40000000);
	assert(choice->alternatives[0].value_range.is_extensible);
	assert(!choice->alternatives[0].size_constraint.has_size_constraint);
	assert(choice->alternatives[0].location.file &&
		choice->alternatives[0].location.file[0]);
	assert(choice->alternatives[0].location.line == 6);
	assert(!strcmp(choice->alternatives[1].source_name, "secondValue"));
	assert(choice->alternatives[1].type_ref.kind == ASN1TYPED_REF_PRIMITIVE);
	assert(choice->alternatives[1].type_ref.primitive_kind ==
		ASN1TYPED_PRIMITIVE_INTEGER);
	assert(choice->alternatives[1].value_range.has_value_range);
	assert(choice->alternatives[1].value_range.lower_bound == 32);
	assert(choice->alternatives[1].value_range.upper_bound == 47);
	assert(choice->alternatives[1].value_range.is_extensible);
	assert(!choice->alternatives[1].size_constraint.has_size_constraint);
	assert(!strcmp(choice->alternatives[2].source_name, "choice-Extensions"));
	assert(choice->alternatives[2].type_ref.kind == ASN1TYPED_REF_NAMED);
	assert(!strcmp(choice->alternatives[2].type_ref.module,
		"InlineIntegerChoice"));
	assert(!strcmp(choice->alternatives[2].type_ref.source_name,
		"ParameterizedContainer"));
	assert(choice->alternatives[2].type_ref.actual_count == 1);
	assert(choice->alternatives[2].type_ref.actuals[0].kind ==
		ASN1TYPED_ACTUAL_OBJECT_SET_REFERENCE);
	assert(!strcmp(choice->alternatives[2].type_ref.actuals[0].module,
		"InlineIntegerChoice"));
	assert(!strcmp(choice->alternatives[2].type_ref.actuals[0].source_name,
		"ExtensionSet"));
	assert(!choice->alternatives[2].value_range.has_value_range);
	assert(choice->alternatives[2].location.file);
	/* The tree has been deleted; owned values and binding remain readable. */
	assert(choice->alternatives[0].value_range.upper_bound == 40000000);
	assert(!strcmp(choice->alternatives[2].type_ref.actuals[0].source_name,
		"ExtensionSet"));
	asn1typed_module_clear(&ir);
	asn1typed_module_clear(&ir);

	tree = asn1p_parse_buffer(unsupported, -1,
		"inline-integer-choice-bad.asn", 1, A1P_NOFLAGS);
	assert(tree && asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	assert(asn1typed_extract_module(tree, "InlineIntegerChoiceBad", &ir,
		error, sizeof(error)) == -1);
	assert(strcmp(error, "C.bad: unsupported inline INTEGER constraint") == 0);
	assert_ir_cleared(&ir);
	asn1p_delete(tree);
	puts("CHOICE inline INTEGER range ownership and fail-closed boundary: PASS");
}

static void
check_inline_bit_string_field_size(void) {
	static const char source[] = "BitStringFieldSize DEFINITIONS ::= BEGIN\n"
		"S ::= SEQUENCE { plain BIT STRING, sized BIT STRING (SIZE(22..32)) }\n"
		"END\n";
	static const char unsupported[] = "UnsupportedBitStringFieldSize DEFINITIONS ::= BEGIN\n"
		"S ::= SEQUENCE { x BIT STRING (SIZE(1 | 3)) }\nEND\n";
	asn1typed_module_t ir = {0};
	asn1typed_type_t *sequence;
	asn1p_t *tree = asn1p_parse_buffer(source, -1, "bit-string-field-size.asn",
		1, A1P_NOFLAGS);
	char error[256] = {0};
	assert(tree && asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	assert(asn1typed_extract_module(tree, "BitStringFieldSize", &ir,
		error, sizeof(error)) == 0);
	asn1p_delete(tree);
	sequence = find_type(&ir, "S");
	assert(sequence && sequence->field_count == 2);
	assert(!strcmp(sequence->fields[0].source_name, "plain"));
	assert(sequence->fields[0].type.kind == ASN1TYPED_REF_PRIMITIVE);
	assert(sequence->fields[0].type.primitive_kind == ASN1TYPED_PRIMITIVE_BIT_STRING);
	assert(!sequence->fields[0].size_constraint.has_size_constraint);
	assert(!strcmp(sequence->fields[1].source_name, "sized"));
	assert(sequence->fields[1].type.kind == ASN1TYPED_REF_PRIMITIVE);
	assert(sequence->fields[1].type.primitive_kind == ASN1TYPED_PRIMITIVE_BIT_STRING);
	assert(sequence->fields[1].size_constraint.has_size_constraint);
	assert(sequence->fields[1].size_constraint.lower_bound == 22);
	assert(sequence->fields[1].size_constraint.upper_bound == 32);
	assert(!sequence->fields[1].size_constraint.is_extensible);
	asn1typed_module_clear(&ir);
	tree = asn1p_parse_buffer(unsupported, -1, "unsupported-bit-string-size.asn",
		1, A1P_NOFLAGS);
	assert(tree && asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	assert(asn1typed_extract_module(tree, "UnsupportedBitStringFieldSize", &ir,
		error, sizeof(error)) == -1);
	assert(strstr(error, "inline constrained type is unsupported") != NULL);
	assert_ir_cleared(&ir);
	asn1p_delete(tree);
	puts("BIT STRING field SIZE ownership: PASS (parser tree destroyed)");
}

static void
check_named_bit_string_rejected(void) {
	static const char source[] = "NamedBitString DEFINITIONS ::= BEGIN\n"
		"NamedBits ::= BIT STRING { x(0), y(1) }\nEND\n";
	asn1typed_module_t ir = {0};
	char error[256] = {0};
	asn1p_t *tree = asn1p_parse_buffer(source, -1, "named-bit-string.asn",
		1, A1P_NOFLAGS);
	assert(tree && asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	assert(asn1typed_extract_module(tree, "NamedBitString", &ir,
		error, sizeof(error)) == -1);
	assert(error[0] != '\0');
	assert_ir_cleared(&ir);
	asn1typed_module_clear(&ir);
	asn1p_delete(tree);
	puts("Named BIT STRING fail-closed: PASS");
}

static void
check_named_bit_string_one_size(void) {
	static const char source[] = "NamedBitSize DEFINITIONS ::= BEGIN\n"
		"S ::= SEQUENCE { a BIT STRING { x(0), y(1) } (SIZE(8)),\n"
		" b BIT STRING { x(1) } (SIZE(16, ...)), c Outer }\n"
		"Bits ::= BIT STRING { x(0) } (SIZE(8, ...))\n"
		"Outer ::= SEQUENCE { b Bits }\nEND\n";
	static const char range[] = "NamedBitRange DEFINITIONS ::= BEGIN\n"
		"S ::= SEQUENCE { a BIT STRING { x(0), y(1) } (SIZE(1..8)) }\nEND\n";
	asn1typed_module_t ir = {0};
	const asn1typed_type_t *t;
	char error[256] = {0};
	asn1p_t *tree = asn1p_parse_buffer(source, -1, "named-bit-size.asn",
		1, A1P_NOFLAGS);
	assert(tree && asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	assert(asn1typed_extract_module(tree, "NamedBitSize", &ir,
		error, sizeof(error)) == 0);
	asn1p_delete(tree);
	t = find_type(&ir, "S");
	assert(t && t->field_count == 3);
	assert(t->fields[0].type.primitive_kind == ASN1TYPED_PRIMITIVE_BIT_STRING);
	assert(t->fields[0].size_constraint.lower_bound == 8 &&
		t->fields[0].size_constraint.upper_bound == 8 &&
		!t->fields[0].size_constraint.is_extensible);
	assert(t->fields[1].size_constraint.lower_bound == 16 &&
		t->fields[1].size_constraint.upper_bound == 16 &&
		t->fields[1].size_constraint.is_extensible);
	t = find_type(&ir, "Bits");
	assert(t && t->primitive_kind == ASN1TYPED_PRIMITIVE_BIT_STRING);
	assert(t->size_constraint.lower_bound == 8 && t->size_constraint.is_extensible);
	asn1typed_module_clear(&ir);
	tree = asn1p_parse_buffer(range, -1, "named-bit-range.asn", 1, A1P_NOFLAGS);
	assert(tree && asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	assert(asn1typed_extract_module(tree, "NamedBitRange", &ir,
		error, sizeof(error)) == -1);
	asn1p_delete(tree);
	puts("Named BIT STRING of one root SIZE: PASS");
}

static void
expect_rejected(const char *source, const char *module_name) {
	asn1p_t *tree = asn1p_parse_buffer(source, -1, "negative-t2.asn", 1,
		A1P_NOFLAGS);
	asn1typed_module_t ir;
	char error[256];
	assert(tree != NULL);
	assert(asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	assert(asn1typed_extract_module(tree, module_name, &ir,
		error, sizeof(error)) != 0);
	assert(error[0] != '\0');
	assert_ir_cleared(&ir);
	asn1p_delete(tree);
}

static asn1p_expr_t *fixture_declaration(asn1p_t *tree, const char *name);
static asn1typed_bound_instance_t *find_bound_instance(
		asn1typed_module_t *ir, const char *generic, const char *actual);

static void
hide_bound_body_templates(asn1p_t *tree) {
	static const char *const names[] = {
		"ShapeInner", "ShapeOuter", "BoundBodyUse", "ShapeList",
		"SequenceOfBodyUse", "SequenceOfBodyMessage"
	};
	size_t i;
	for(i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
		asn1p_expr_t *decl = fixture_declaration(tree, names[i]);
		assert(decl);
		decl->meta_type = AMT_VALUE;
	}
}

static void
check_enumerated_extensibility(void) {
	static const char source[] =
		"EnumExtensibility DEFINITIONS ::= BEGIN\n"
		"ClosedEnum ::= ENUMERATED { alpha, beta }\n"
		"OpenEnum ::= ENUMERATED { alpha, beta, ... }\n"
		"ExtendedEnum ::= ENUMERATED { alpha, ..., beta, gamma }\n"
		"END\n";
	asn1p_t *tree = asn1p_parse_buffer(source, -1, "enum-extensibility.asn",
		1, A1P_NOFLAGS);
	asn1typed_module_t ir;
	asn1typed_type_t *closed, *open, *extended;
	char error[256];
	assert(tree != NULL);
	assert(asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	assert(asn1typed_extract_module(tree, "EnumExtensibility", &ir,
		error, sizeof(error)) == 0);
	asn1p_delete(tree);
	closed = find_type(&ir, "ClosedEnum");
	open = find_type(&ir, "OpenEnum");
	extended = find_type(&ir, "ExtendedEnum");
	assert(closed && closed->kind == ASN1TYPED_TYPE_ENUMERATED);
	assert(!closed->is_extensible);
	assert(open && open->kind == ASN1TYPED_TYPE_ENUMERATED);
	assert(open->is_extensible);
	assert(closed->enum_item_count == 2 && open->enum_item_count == 2);
	assert(!strcmp(closed->enum_items[0].source_name, "alpha"));
	assert(!strcmp(closed->enum_items[1].source_name, "beta"));
	assert(!strcmp(open->enum_items[0].source_name, "alpha"));
	assert(!strcmp(open->enum_items[1].source_name, "beta"));
	assert(extended && extended->kind == ASN1TYPED_TYPE_ENUMERATED);
	assert(extended->is_extensible && extended->enum_item_count == 3);
	assert(!strcmp(extended->enum_items[0].source_name, "alpha"));
	assert(!extended->enum_items[0].is_extension_addition);
	assert(!strcmp(extended->enum_items[1].source_name, "beta"));
	assert(extended->enum_items[1].is_extension_addition);
	assert(!strcmp(extended->enum_items[2].source_name, "gamma"));
	assert(extended->enum_items[2].is_extension_addition);
	assert(!closed->enum_items[0].is_extension_addition &&
		!open->enum_items[1].is_extension_addition);
	asn1typed_module_clear(&ir);
}

static void
expect_bad_enum_marker_shape(int second_marker) {
	static const char source[] =
		"EnumExtensibility DEFINITIONS ::= BEGIN\n"
		"OpenEnum ::= ENUMERATED { alpha, beta, ... }\nEND\n";
	asn1p_t *tree = asn1p_parse_buffer(source, -1, "bad-enum-extensibility.asn",
		1, A1P_NOFLAGS);
	asn1p_expr_t *decl, *alpha, *beta, *marker;
	asn1typed_module_t ir;
	char error[256];
	assert(tree != NULL);
	assert(asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	decl = fixture_declaration(tree, "OpenEnum");
	assert(decl != NULL);
	alpha = TQ_FIRST(&decl->members);
	assert(alpha != NULL);
	beta = TQ_NEXT(alpha, next);
	assert(beta != NULL);
	marker = TQ_NEXT(beta, next);
	assert(marker != NULL && marker->expr_type == A1TC_EXTENSIBLE);
	if(second_marker) {
		beta->expr_type = A1TC_EXTENSIBLE;
	} else {
		/* Put the existing marker before all root items. */
		TQ_NEXT(marker, next) = alpha;
		TQ_NEXT(beta, next) = NULL;
		decl->members.tq_head = marker;
		decl->members.tq_tail = &TQ_NEXT(beta, next);
	}
	memset(&ir, 0, sizeof(ir));
	assert(asn1typed_extract_module(tree, "EnumExtensibility", &ir,
		error, sizeof(error)) == -1);
	assert(error[0] != '\0');
	assert(ir.source_name == NULL && ir.types == NULL);
	asn1typed_module_clear(&ir);
	asn1typed_module_clear(&ir);
	asn1p_delete(tree);
}

static void
expect_bad_enum_post_marker_child(void) {
	static const char source[] =
		"EnumExtensibility DEFINITIONS ::= BEGIN\n"
		"OpenEnum ::= ENUMERATED { alpha, ..., beta }\nEND\n";
	asn1p_t *tree = asn1p_parse_buffer(source, -1,
		"bad-enum-post-marker.asn", 1, A1P_NOFLAGS);
	asn1p_expr_t *decl, *marker, *beta;
	asn1typed_module_t ir;
	char error[256];
	assert(tree != NULL);
	assert(asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	decl = fixture_declaration(tree, "OpenEnum");
	assert(decl != NULL);
	marker = TQ_FIRST(&decl->members);
	assert(marker != NULL && marker->expr_type == A1TC_UNIVERVAL);
	marker = TQ_NEXT(marker, next);
	assert(marker != NULL && marker->expr_type == A1TC_EXTENSIBLE);
	beta = TQ_NEXT(marker, next);
	assert(beta != NULL && beta->expr_type == A1TC_UNIVERVAL);
	/* Keep a post-marker child, but make it fail the named-value item contract. */
	beta->meta_type = AMT_TYPE;
	memset(&ir, 0, sizeof(ir));
	assert(asn1typed_extract_module(tree, "EnumExtensibility", &ir,
		error, sizeof(error)) == -1);
	assert(error[0] != '\0');
	assert(ir.source_name == NULL && ir.types == NULL);
	asn1typed_module_clear(&ir);
	asn1typed_module_clear(&ir);
	asn1p_delete(tree);
}

static void
check_parameterized_reference_identity(void) {
	asn1p_t *tree = asn1p_parse_file(T5_FIXTURE, A1P_NOFLAGS);
	asn1p_expr_t *sequence, *bad_sequence_of;
	asn1p_expr_t *root_field, *root_container, *root_message;
	asn1p_expr_t *shape_inner, *shape_outer, *body_use;
	asn1typed_module_t ir;
	asn1typed_type_t *a, *again, *b;
	char error[256];
	assert(tree != NULL);
	assert(asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	sequence = fixture_declaration(tree, "SequenceUse");
	bad_sequence_of = fixture_declaration(tree, "BadSequenceOf");
	root_field = fixture_declaration(tree, "B7A-Field");
	root_container = fixture_declaration(tree, "B7A-Container");
	root_message = fixture_declaration(tree, "RootMessage");
	shape_inner = fixture_declaration(tree, "ShapeInner");
	shape_outer = fixture_declaration(tree, "ShapeOuter");
	body_use = fixture_declaration(tree, "BoundBodyUse");
	assert(sequence && bad_sequence_of && root_field && root_container && root_message &&
		shape_inner && shape_outer && body_use);
	sequence->meta_type = AMT_VALUE;
	bad_sequence_of->meta_type = AMT_VALUE;
	root_field->meta_type = AMT_VALUE;
	root_container->meta_type = AMT_VALUE;
	root_message->meta_type = AMT_VALUE;
	shape_inner->meta_type = AMT_VALUE;
	shape_outer->meta_type = AMT_VALUE;
	body_use->meta_type = AMT_VALUE;
	fixture_declaration(tree, "ShapeList")->meta_type = AMT_VALUE;
	fixture_declaration(tree, "SequenceOfBodyUse")->meta_type = AMT_VALUE;
	fixture_declaration(tree, "SequenceOfBodyMessage")->meta_type = AMT_VALUE;
	assert(asn1typed_extract_module(tree, "ParameterizedReferenceB7A", &ir,
		error, sizeof(error)) == 0);
	assert(ir.bound_instance_count == 0);
	/* The owned binding must not depend on the parser/fixer tree. */
	asn1p_delete(tree);
	a = find_type(&ir, "UseA");
	again = find_type(&ir, "UseAAgain");
	b = find_type(&ir, "UseB");
	assert(a && again && b);
	assert(a->alternatives[0].type_ref.actual_count == 1);
	assert(again->alternatives[0].type_ref.actual_count == 1);
	assert(b->alternatives[0].type_ref.actual_count == 1);
	assert(!strcmp(a->alternatives[0].type_ref.module, "ParameterizedReferenceB7A"));
	assert(!strcmp(a->alternatives[0].type_ref.source_name, "Target"));
	assert(!strcmp(a->alternatives[0].type_ref.actuals[0].module,
		"ParameterizedReferenceB7A"));
	assert(!strcmp(a->alternatives[0].type_ref.actuals[0].source_name, "SetA"));
	assert(a->alternatives[0].type_ref.actuals[0].kind ==
		ASN1TYPED_ACTUAL_OBJECT_SET_REFERENCE);
	assert(asn1typed_type_ref_equal(&a->alternatives[0].type_ref,
		&again->alternatives[0].type_ref));
	assert(!asn1typed_type_ref_equal(&a->alternatives[0].type_ref,
		&b->alternatives[0].type_ref));
	assert(!strcmp(b->alternatives[0].type_ref.actuals[0].source_name, "SetB"));
	{
		asn1typed_bound_instance_t *instance_a, *instance_again, *instance_b;
		assert(asn1typed_module_add_bound_instance(&ir,
			&a->alternatives[0].type_ref, NULL) == 0);
		assert(asn1typed_module_add_bound_instance(&ir,
			&again->alternatives[0].type_ref, NULL) == 0);
		assert(asn1typed_module_add_bound_instance(&ir,
			&b->alternatives[0].type_ref, NULL) == 0);
		assert(ir.bound_instance_count == 2);
		assert(asn1typed_module_add_bound_instance(&ir,
			&again->alternatives[0].type_ref, &instance_again) == 0);
		assert(asn1typed_module_add_bound_instance(&ir,
			&a->alternatives[0].type_ref, &instance_a) == 0);
		assert(asn1typed_module_add_bound_instance(&ir,
			&b->alternatives[0].type_ref, &instance_b) == 0);
		assert(instance_a == instance_again);
		assert(instance_a != instance_b);
		assert(!instance_a->body_materialized && !instance_b->body_materialized);
		assert(asn1typed_type_ref_equal(&instance_a->identity,
			&a->alternatives[0].type_ref));
		assert(asn1typed_type_ref_equal(&instance_b->identity,
			&b->alternatives[0].type_ref));
		assert(instance_a->identity.actuals[0].source_name !=
			a->alternatives[0].type_ref.actuals[0].source_name);
		assert(!strcmp(instance_a->identity.actuals[0].source_name, "SetA"));
		assert(!strcmp(instance_b->identity.actuals[0].source_name, "SetB"));
	}
	assert(a->alternatives[0].type_ref.actual_count == 1);
	assert(again->alternatives[0].type_ref.actual_count == 1);
	assert(b->alternatives[0].type_ref.actual_count == 1);
	assert(a->alternatives[0].type_ref.kind == ASN1TYPED_REF_NAMED);
	assert(a->alternatives[0].type_ref.actual_count != 0);
	assert(find_type(&ir, "OrdinaryUse")->alternatives[0].type_ref.actual_count == 0);
	asn1typed_module_clear(&ir);
}

static void
check_bound_instance_rejects_invalid_keys(void) {
	asn1typed_module_t ir;
	asn1typed_type_ref_t ordinary = {0}, malformed = {0};
	asn1typed_type_actual_t actual = {
		ASN1TYPED_ACTUAL_OBJECT_SET_REFERENCE, "Fixture", "SetA"
	};
	asn1typed_bound_instance_t *instance = NULL;
	assert(asn1typed_module_init(&ir, "Fixture", "<fixture>", 1) == 0);
	assert(asn1typed_type_ref_init(&ordinary, "Fixture", "Ordinary") == 0);
	assert(asn1typed_module_add_bound_instance(&ir, &ordinary, &instance) != 0);
	assert(instance == NULL && ir.bound_instance_count == 0);
	assert(asn1typed_type_ref_init_parameterized(&malformed, "Fixture", "Target",
		&actual, 1) == 0);
	free(malformed.actuals[0].source_name);
	malformed.actuals[0].source_name = NULL;
	assert(asn1typed_module_add_bound_instance(&ir, &malformed, &instance) != 0);
	assert(instance == NULL && ir.bound_instance_count == 0);
	asn1typed_type_ref_clear(&malformed);
	asn1typed_type_ref_clear(&ordinary);
	asn1typed_module_clear(&ir);
	asn1typed_module_clear(&ir);
}

static void
check_bound_instance_body_attachment(void) {
	asn1typed_module_t ir;
	asn1typed_type_ref_t identity = {0};
	asn1typed_type_ref_t sequence_of_identity = {0};
	asn1typed_type_ref_t inline_identity = {0};
	asn1typed_type_actual_t actual = {
		ASN1TYPED_ACTUAL_OBJECT_SET_REFERENCE, "Fixture", "SetA"
	};
	asn1typed_type_t body = {0};
	asn1typed_type_t enum_body = {0};
	asn1typed_class_field_relation_t relation = {
		"Fixture", "TestClass", "Value", 0, 1, "id"
	};
	size_t index;
	size_t sequence_of_index;
	assert(asn1typed_module_init(&ir, "Fixture", "<fixture>", 1) == 0);
	assert(asn1typed_type_ref_init_parameterized(&identity, "Fixture", "Outer",
		&actual, 1) == 0);
	assert(asn1typed_module_add_bound_instance(&ir, &identity, NULL) == 0);
	index = 0;
	/* Build a detached temporary body with the existing target-neutral API. */
	memset(&body, 0, sizeof(body));
	body.kind = ASN1TYPED_TYPE_SEQUENCE;
	assert(asn1typed_type_add_primitive_field(&body, "id",
		ASN1TYPED_PRIMITIVE_INTEGER, ASN1TYPED_PRESENCE_MANDATORY,
		"<fixture>", 0) == 0);
	assert(asn1typed_type_add_class_field(&body, "value",
		ASN1TYPED_FIELD_CLASS_FIELD_SELECTED_TYPE, NULL, &relation,
		ASN1TYPED_PRESENCE_MANDATORY, "<fixture>", 0) == 0);
	relation.actual_index = 1;
	/* Rebuild with an out-of-range relation to prove no body is published. */
	asn1typed_type_clear(&body);
	memset(&body, 0, sizeof(body));
	body.kind = ASN1TYPED_TYPE_SEQUENCE;
	assert(asn1typed_type_add_class_field(&body, "value",
		ASN1TYPED_FIELD_CLASS_FIELD_SELECTED_TYPE, NULL, &relation,
		ASN1TYPED_PRESENCE_MANDATORY, "<fixture>", 0) == 0);
	assert(asn1typed_bound_instance_set_body(&ir, index, &body) != 0);
	assert(!ir.bound_instances[0].body_materialized &&
		ir.bound_instances[0].body.fields == NULL);
	asn1typed_type_clear(&body);
	memset(&body, 0, sizeof(body));
	body.kind = ASN1TYPED_TYPE_SEQUENCE;
	relation.actual_index = 0;
	assert(asn1typed_type_add_class_field(&body, "invalid",
		ASN1TYPED_FIELD_CLASS_FIELD_SELECTED_TYPE, NULL, &relation,
		ASN1TYPED_PRESENCE_MANDATORY, "<fixture>", 0) == 0);
	body.fields[0].type_semantics = (asn1typed_field_type_semantics_e)99;
	assert(asn1typed_bound_instance_set_body(&ir, index, &body) != 0);
	assert(!ir.bound_instances[0].body_materialized &&
		ir.bound_instances[0].body.fields == NULL);
	asn1typed_type_clear(&body);
	memset(&body, 0, sizeof(body));
	body.kind = ASN1TYPED_TYPE_SEQUENCE;
	assert(asn1typed_type_add_primitive_field(&body, "id",
		ASN1TYPED_PRIMITIVE_INTEGER, ASN1TYPED_PRESENCE_MANDATORY,
		"<fixture>", 0) == 0);
	assert(asn1typed_type_add_class_field(&body, "value",
		ASN1TYPED_FIELD_CLASS_FIELD_SELECTED_TYPE, NULL, &relation,
		ASN1TYPED_PRESENCE_MANDATORY, "<fixture>", 0) == 0);
	assert(asn1typed_bound_instance_set_body(&ir, index, &body) == 0);
	assert(ir.bound_instances[0].body_materialized);
	assert(ir.bound_instances[0].body.field_count == 2 && body.fields == NULL);
	asn1typed_type_clear(&body);
	assert(asn1typed_type_ref_init_parameterized(&inline_identity,
		"Fixture", "OuterInline", &actual, 1) == 0);
	assert(asn1typed_module_add_bound_instance(&ir, &inline_identity, NULL) == 0);
	enum_body.kind = ASN1TYPED_TYPE_ENUMERATED;
	enum_body.is_extensible = 1;
	assert(asn1typed_type_add_enum_item_ex(&enum_body, "alpha", 0,
		"<fixture>", 1) == 0);
	assert(asn1typed_type_add_enum_item_ex(&enum_body, "beta", 1,
		"<fixture>", 2) == 0);
	body.kind = ASN1TYPED_TYPE_SEQUENCE;
	assert(asn1typed_type_add_inline_enumerated_field(&body, "mode",
		&enum_body, ASN1TYPED_PRESENCE_OPTIONAL, "<fixture>", 3) == 0);
	assert(asn1typed_bound_instance_set_body(&ir, 1, &body) == 0);
	assert(ir.bound_instances[1].body_materialized &&
		ir.bound_instances[1].body.fields[0].type_semantics ==
		ASN1TYPED_FIELD_INLINE_ENUMERATED);
	asn1typed_type_clear(&enum_body);
	assert(asn1typed_type_ref_init_parameterized(&sequence_of_identity,
		"Fixture", "OuterOf", &actual, 1) == 0);
	assert(asn1typed_module_add_bound_instance(&ir, &sequence_of_identity,
		NULL) == 0);
	sequence_of_index = ir.bound_instance_count - 1;
	memset(&body, 0, sizeof(body));
	body.kind = ASN1TYPED_TYPE_SEQUENCE_OF;
	body.size_constraint.has_size_constraint = 1;
	body.size_constraint.lower_bound = 1;
	body.size_constraint.upper_bound = 4;
	assert(asn1typed_type_ref_init_parameterized(&body.element_type,
		"Fixture", "Item", &actual, 1) == 0);
	free(body.element_type.actuals[0].source_name);
	body.element_type.actuals[0].source_name = NULL;
	assert(asn1typed_bound_instance_set_body(&ir, sequence_of_index, &body) != 0);
	assert(!ir.bound_instances[sequence_of_index].body_materialized &&
		ir.bound_instances[sequence_of_index].body.kind == 0 &&
		!ir.bound_instances[sequence_of_index].body.element_type.module &&
		ir.bound_instances[sequence_of_index].identity.actual_count == 1 &&
		!strcmp(ir.bound_instances[sequence_of_index].identity.actuals[0].source_name,
			"SetA"));
	asn1typed_type_clear(&body);
	asn1typed_type_ref_clear(&identity);
	asn1typed_type_ref_clear(&inline_identity);
	asn1typed_type_ref_clear(&sequence_of_identity);
	asn1typed_module_clear(&ir);
	asn1typed_module_clear(&ir);
}

static asn1p_expr_t *
fixture_declaration(asn1p_t *tree, const char *name) {
	asn1p_module_t *module;
	asn1p_expr_t *decl;
	TQ_FOR(module, &tree->modules, mod_next)
		TQ_FOR(decl, &module->members, next)
			if(decl->Identifier && !strcmp(decl->Identifier, name)) return decl;
	return NULL;
}

static void
check_sequence_of_bound_specialization(void) {
	asn1p_t *tree = asn1p_parse_file(T5_FIXTURE, A1P_NOFLAGS);
	asn1typed_module_t ir;
	asn1typed_bound_instance_t *list_a, *list_b, *item_a, *item_b;
	char error[512];
	assert(tree && asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	if(asn1typed_extract_message(tree, "ParameterizedReferenceB7A",
			"SequenceOfBodyMessage", &ir, error, sizeof(error))) {
		fprintf(stderr, "B7b SEQUENCE OF extraction failed: %s\n", error);
		assert(0);
	}
	assert(ir.bound_instance_count == 4);
	list_a = find_bound_instance(&ir, "ShapeList", "BodySetA");
	list_b = find_bound_instance(&ir, "ShapeList", "BodySetB");
	item_a = find_bound_instance(&ir, "ShapeInner", "BodySetA");
	item_b = find_bound_instance(&ir, "ShapeInner", "BodySetB");
	assert(list_a && list_b && item_a && item_b && list_a != list_b);
	assert(list_a->body_materialized && list_b->body_materialized);
	assert(list_a->body.kind == ASN1TYPED_TYPE_SEQUENCE_OF &&
		list_a->body.size_constraint.has_size_constraint &&
		list_a->body.size_constraint.lower_bound == 1 &&
		list_a->body.size_constraint.upper_bound == 4);
	assert(list_b->body.kind == ASN1TYPED_TYPE_SEQUENCE_OF);
	assert(list_a->body.element_type.kind == ASN1TYPED_REF_NAMED &&
		!strcmp(list_a->body.element_type.module, "ParameterizedReferenceB7A") &&
		!strcmp(list_a->body.element_type.source_name, "ShapeInner") &&
		list_a->body.element_type.actual_count == 1 &&
		!strcmp(list_a->body.element_type.actuals[0].module,
			"ParameterizedReferenceB7A") &&
		!strcmp(list_a->body.element_type.actuals[0].source_name, "BodySetA"));
	assert(list_b->body.element_type.actual_count == 1 &&
		!strcmp(list_b->body.element_type.actuals[0].module,
			"ParameterizedReferenceB7A") &&
		!strcmp(list_b->body.element_type.actuals[0].source_name, "BodySetB"));
	assert(item_a->body_materialized && item_a->body.kind == ASN1TYPED_TYPE_SEQUENCE);
	assert(item_b->body_materialized && item_b->body.kind == ASN1TYPED_TYPE_SEQUENCE);
	/* The repeated SetA field shares one outer instance and its element link. */
	assert(ir.bound_instance_count == 4);
	asn1p_delete(tree);
	list_a = find_bound_instance(&ir, "ShapeList", "BodySetA");
	list_b = find_bound_instance(&ir, "ShapeList", "BodySetB");
	assert(list_a && list_b && list_a->body_materialized &&
		list_a->body.kind == ASN1TYPED_TYPE_SEQUENCE_OF);
	assert(!strcmp(list_a->identity.source_name, "ShapeList") &&
		!strcmp(list_a->identity.module, "ParameterizedReferenceB7A") &&
		!strcmp(list_a->identity.actuals[0].module, "ParameterizedReferenceB7A") &&
		!strcmp(list_a->identity.actuals[0].source_name, "BodySetA"));
	assert(!strcmp(list_a->body.element_type.source_name, "ShapeInner") &&
		!strcmp(list_a->body.element_type.module, "ParameterizedReferenceB7A") &&
		!strcmp(list_a->body.element_type.actuals[0].module,
			"ParameterizedReferenceB7A") &&
		!strcmp(list_a->body.element_type.actuals[0].source_name, "BodySetA"));
	assert(!strcmp(list_b->body.element_type.actuals[0].module,
		"ParameterizedReferenceB7A") &&
		!strcmp(list_b->body.element_type.actuals[0].source_name, "BodySetB"));
	asn1typed_module_clear(&ir);
	asn1typed_module_clear(&ir);
}

static void
check_sequence_of_bound_element_failure(void) {
	asn1p_t *tree = asn1p_parse_file(T5_FIXTURE, A1P_NOFLAGS);
	asn1p_expr_t *generic, *clone = NULL, *rhs, *parameter, *element;
	int i;
	asn1typed_module_t ir;
	char error[512];
	assert(tree && asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	generic = fixture_declaration(tree, "ShapeList");
	assert(generic);
	for(i = 0; i < generic->specializations.pspecs_count; ++i) {
		rhs = generic->specializations.pspec[i].rhs_pspecs;
		parameter = rhs ? TQ_FIRST(&rhs->members) : NULL;
		if(parameter && parameter->constraints &&
			parameter->constraints->containedSubtype) {
			asn1p_value_t *value = parameter->constraints->containedSubtype;
			asn1p_ref_t *actual_ref = value->type == ATV_REFERENCED ?
				value->value.reference : value->type == ATV_TYPE &&
				value->value.v_type ? value->value.v_type->reference : NULL;
			if(actual_ref && actual_ref->comp_count == 1 &&
				actual_ref->components && actual_ref->components[0].name &&
				!strcmp(actual_ref->components[0].name, "BodySetA")) {
				clone = generic->specializations.pspec[i].my_clone;
				break;
			}
		}
	}
	assert(clone);
	element = TQ_FIRST(&clone->members);
	assert(element && element->rhs_pspecs && element->reference &&
		element->reference->components[0].name);
	free(element->reference->components[0].name);
	element->reference->components[0].name = strdup("MissingItem");
	assert(element->reference->components[0].name);
	element->reference->ref_expr = NULL;
	assert(asn1typed_extract_message(tree, "ParameterizedReferenceB7A",
		"SequenceOfBodyMessage", &ir, error, sizeof(error)) != 0);
	assert(strstr(error, "unsupported parameterized target/formal") != NULL);
	assert(ir.source_name == NULL && ir.bound_instances == NULL &&
		ir.bound_instance_count == 0);
	asn1typed_module_clear(&ir);
	asn1typed_module_clear(&ir);
	asn1p_delete(tree);
}

static asn1p_ref_t *
fixture_actual_ref(asn1p_expr_t *decl) {
	asn1p_expr_t *alternative = TQ_FIRST(&decl->members);
	asn1p_expr_t *parameter = alternative && alternative->rhs_pspecs ?
		TQ_FIRST(&alternative->rhs_pspecs->members) : NULL;
	asn1p_value_t *value;
	asn1p_constraint_t *constraint;
	asn1p_expr_t *expr;
	assert(parameter && parameter->constraints &&
		parameter->constraints->type == ACT_EL_TYPE);
	value = parameter->constraints->containedSubtype;
	assert(value);
	if(value->type == ATV_REFERENCED) return value->value.reference;
	if(value->type == ATV_TYPE) {
		expr = value->value.v_type;
		assert(expr && expr->expr_type == A1TC_REFERENCE && expr->reference);
		return expr->reference;
	}
	assert(value->type == ATV_VALUESET && (constraint = value->value.constraint) &&
		constraint->containedSubtype);
	value = constraint->containedSubtype;
	assert(value->type == ATV_REFERENCED && value->value.reference);
	return value->value.reference;
}

static void
expect_bad_parameterized_actual(int failure_kind) {
	asn1p_t *tree = asn1p_parse_file(T5_FIXTURE, A1P_NOFLAGS);
	asn1p_expr_t *decl;
	asn1p_expr_t *alternative, *parameter;
	asn1p_ref_t *ref;
	asn1typed_module_t ir;
	char error[256];
	assert(tree && asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	decl = fixture_declaration(tree, "UseA");
	assert(decl);
	alternative = TQ_FIRST(&decl->members);
	parameter = TQ_FIRST(&alternative->rhs_pspecs->members);
	if(failure_kind == 2) {
		/* A setting with the wrong representation must fail closed. */
		parameter->constraints->type = ACT_CA_SET;
	} else {
		ref = fixture_actual_ref(decl);
		free(ref->components[0].name);
		ref->components[0].name = strdup(failure_kind == 0 ? "MissingSet" : "Named");
		assert(ref->components[0].name);
		ref->ref_expr = NULL;
	}
	assert(asn1typed_extract_module(tree, "ParameterizedReferenceB7A", &ir,
		error, sizeof(error)) != 0);
	assert(error[0]);
	assert(ir.source_name == NULL && ir.types == NULL && ir.type_count == 0);
	asn1typed_module_clear(&ir);
	asn1typed_module_clear(&ir);
	asn1p_delete(tree);
}

static void
check_parameterized_sequence_field(void) {
	asn1p_t *tree = asn1p_parse_file(T5_FIXTURE, A1P_NOFLAGS);
	asn1typed_module_t ir;
	asn1typed_type_t *type, *other;
	char error[256];
	assert(tree && asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	hide_bound_body_templates(tree);
	fixture_declaration(tree, "B7A-Field")->meta_type = AMT_VALUE;
	fixture_declaration(tree, "B7A-Container")->meta_type = AMT_VALUE;
	fixture_declaration(tree, "RootMessage")->meta_type = AMT_VALUE;
	assert(asn1typed_extract_module(tree, "ParameterizedReferenceB7A", &ir,
		error, sizeof(error)) == 0);
	asn1p_delete(tree);
	type = find_type(&ir, "SequenceUse");
	other = find_type(&ir, "SequenceUseB");
	assert(type && type->kind == ASN1TYPED_TYPE_SEQUENCE && type->field_count == 1);
	assert(!strcmp(type->fields[0].source_name, "field"));
	assert(type->fields[0].presence == ASN1TYPED_PRESENCE_OPTIONAL);
	assert(type->fields[0].type.kind == ASN1TYPED_REF_NAMED);
	assert(!strcmp(type->fields[0].type.module, "ParameterizedReferenceB7A"));
	assert(!strcmp(type->fields[0].type.source_name, "Target"));
	assert(type->fields[0].type.actual_count == 1);
	assert(type->fields[0].type.actuals[0].kind ==
		ASN1TYPED_ACTUAL_OBJECT_SET_REFERENCE);
	assert(!strcmp(type->fields[0].type.actuals[0].module,
		"ParameterizedReferenceB7A"));
	assert(!strcmp(type->fields[0].type.actuals[0].source_name, "SetA"));
	assert(other && !asn1typed_type_ref_equal(&type->fields[0].type,
		&other->fields[0].type));
	assert(find_type(&ir, "OrdinaryUse")->alternatives[0].type_ref.actual_count == 0);
    type = find_type(&ir, "BadSequenceOf");
    assert(type && type->kind == ASN1TYPED_TYPE_SEQUENCE_OF);
    assert(type->element_type.actual_count == 1);
    assert(!strcmp(type->element_type.actuals[0].source_name, "SetA"));
	asn1typed_module_clear(&ir);
}

static void
check_parameterized_closure_rejected(void) {
	asn1p_t *tree = asn1p_parse_file(T5_FIXTURE, A1P_NOFLAGS);
	asn1typed_module_t ir;
	char error[256];
	assert(tree && asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	assert(asn1typed_extract_message(tree, "ParameterizedReferenceB7A",
		"RootMessage", &ir, error, sizeof(error)) != 0);
	assert(strstr(error, "ParameterizedReferenceB7A.Target") != NULL);
	assert(strstr(error, "specialization body is not a supported SEQUENCE") != NULL);
	assert(ir.source_name == NULL && ir.types == NULL && ir.type_count == 0);
	assert(ir.bound_instances == NULL && ir.bound_instance_count == 0);
	asn1typed_module_clear(&ir);
	asn1typed_module_clear(&ir);
	asn1p_delete(tree);
}

static asn1typed_bound_instance_t *
find_bound_instance(asn1typed_module_t *ir, const char *generic,
		const char *actual) {
	size_t i;
	for(i = 0; i < ir->bound_instance_count; ++i) {
		asn1typed_bound_instance_t *instance = &ir->bound_instances[i];
		if(!strcmp(instance->identity.source_name, generic) &&
			instance->identity.actual_count == 1 &&
			!strcmp(instance->identity.actuals[0].source_name, actual)) return instance;
	}
	return NULL;
}

static void
check_bound_specialization_materialization(void) {
	asn1p_t *tree = asn1p_parse_file(T5_FIXTURE, A1P_NOFLAGS);
	asn1typed_module_t ir;
	asn1typed_bound_instance_t *set_a, *set_b;
	asn1typed_field_t *id, *criticality, *value;
	char error[512];
	assert(tree && asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	if(asn1typed_extract_message(tree, "ParameterizedReferenceB7A",
		"BodyUseMessage", &ir, error, sizeof(error))) {
		fprintf(stderr, "B7b.2b synthetic extraction failed: %s\n", error);
		assert(0);
	}
	assert(ir.bound_instance_count == 2);
	set_a = find_bound_instance(&ir, "ShapeOuter", "BodySetA");
	set_b = find_bound_instance(&ir, "ShapeOuter", "BodySetB");
	assert(set_a && set_b && set_a != set_b);
	assert(set_a->body_materialized && set_b->body_materialized);
	assert(set_a->body.kind == ASN1TYPED_TYPE_SEQUENCE &&
		set_a->body.field_count == 3);
	assert(set_b->body.kind == ASN1TYPED_TYPE_SEQUENCE &&
		set_b->body.field_count == 3);
	/* Drop the parser/fixer tree before inspecting every owned field value. */
	asn1p_delete(tree);
	set_a = find_bound_instance(&ir, "ShapeOuter", "BodySetA");
	set_b = find_bound_instance(&ir, "ShapeOuter", "BodySetB");
	assert(set_a && set_b && set_a != set_b);
	id = &set_a->body.fields[0];
	criticality = &set_a->body.fields[1];
	value = &set_a->body.fields[2];
	assert(!strcmp(id->source_name, "id") &&
		id->type_semantics == ASN1TYPED_FIELD_FIXED_TYPE &&
		id->type.kind == ASN1TYPED_REF_PRIMITIVE &&
		id->type.primitive_kind == ASN1TYPED_PRIMITIVE_INTEGER &&
		!id->has_class_field_relation);
	assert(!strcmp(criticality->source_name, "criticality") &&
		criticality->type_semantics == ASN1TYPED_FIELD_FIXED_TYPE &&
		criticality->type.kind == ASN1TYPED_REF_NAMED &&
		!strcmp(criticality->type.source_name, "B7A-Criticality") &&
		criticality->has_class_field_relation);
	assert(!strcmp(criticality->class_field_relation.class_module,
		"ParameterizedReferenceB7A"));
	assert(!strcmp(criticality->class_field_relation.class_source_name,
		"B7A-IES"));
	assert(!strcmp(criticality->class_field_relation.class_field_source_name,
		"criticality"));
	assert(criticality->class_field_relation.actual_index == 0 &&
		criticality->class_field_relation.actual_index < set_a->identity.actual_count);
	assert(criticality->class_field_relation.has_selector &&
		!strcmp(criticality->class_field_relation.selector_source_name, "id"));
	assert(!strcmp(value->source_name, "value") &&
		value->type_semantics == ASN1TYPED_FIELD_CLASS_FIELD_SELECTED_TYPE &&
		!value->type.module && !value->type.source_name &&
		value->has_class_field_relation);
	assert(!strcmp(value->class_field_relation.class_module,
		"ParameterizedReferenceB7A"));
	assert(!strcmp(value->class_field_relation.class_source_name, "B7A-IES"));
	assert(!strcmp(value->class_field_relation.class_field_source_name, "Value"));
	assert(value->class_field_relation.actual_index == 0 &&
		value->class_field_relation.actual_index < set_a->identity.actual_count);
	assert(value->class_field_relation.has_selector &&
		!strcmp(value->class_field_relation.selector_source_name, "id"));
	assert(set_b->body.fields[1].class_field_relation.actual_index <
		set_b->identity.actual_count);
	assert(set_b->body.fields[2].type_semantics ==
		ASN1TYPED_FIELD_CLASS_FIELD_SELECTED_TYPE);
	assert(set_b->body.fields[2].has_class_field_relation &&
		set_b->body.fields[2].class_field_relation.actual_index <
		set_b->identity.actual_count);
	assert(find_type(&ir, "B7A-Criticality") != NULL);
	/* Repeated SetA references deduplicate to one materialized instance; the
	 * selected Value field did not enter ordinary dependency lookup. */
	assert(ir.bound_instance_count == 2);
	asn1typed_module_clear(&ir);
	asn1typed_module_clear(&ir);
}

static asn1p_ref_t *
fixture_specialization_actual(asn1p_expr_t *generic, const char *actual_name) {
	int i;
	if(!generic || !actual_name) return NULL;
	for(i = 0; i < generic->specializations.pspecs_count; ++i) {
		asn1p_expr_t *rhs = generic->specializations.pspec[i].rhs_pspecs;
		asn1p_expr_t *parameter = rhs ? TQ_FIRST(&rhs->members) : NULL;
		asn1p_value_t *value = parameter && parameter->constraints ?
			parameter->constraints->containedSubtype : NULL;
		asn1p_ref_t *ref = NULL;
		if(value && value->type == ATV_REFERENCED) ref = value->value.reference;
		else if(value && value->type == ATV_TYPE && value->value.v_type)
			ref = value->value.v_type->reference;
		if(ref && ref->comp_count == 1 && ref->components &&
			ref->components[0].name &&
			!strcmp(ref->components[0].name, actual_name)) return ref;
	}
	return NULL;
}

static void
replace_fixture_field_actual(asn1p_t *tree, const char *owner_name,
		const char *field_name, const char *actual_name) {
	asn1p_expr_t *owner = fixture_declaration(tree, owner_name), *field, *parameter;
	asn1p_value_t *setting;
	asn1p_ref_t *ref;
	if(!owner) abort();
	TQ_FOR(field, &owner->members, next)
		if(field->Identifier && !strcmp(field->Identifier, field_name)) break;
	if(!field || !field->rhs_pspecs ||
		!(parameter = TQ_FIRST(&field->rhs_pspecs->members)) ||
		!parameter->constraints || !parameter->constraints->containedSubtype) abort();
	setting = parameter->constraints->containedSubtype;
	if(setting->type == ATV_REFERENCED) ref = setting->value.reference;
	else if(setting->type == ATV_TYPE && setting->value.v_type)
		ref = setting->value.v_type->reference;
	else abort();
	if(!ref || ref->comp_count != 1 || !ref->components) abort();
	free(ref->components[0].name);
	ref->components[0].name = strdup(actual_name);
	if(!ref->components[0].name) abort();
	ref->ref_expr = fixture_declaration(tree, actual_name);
	if(!ref->ref_expr) abort();
}

static void
check_bound_specialization_failure_atomicity(int failure_kind) {
	asn1p_t *tree = asn1p_parse_file(T5_FIXTURE, A1P_NOFLAGS);
	asn1p_expr_t *generic, *specialization, *body, *member;
	asn1p_ref_t *actual_ref;
	asn1typed_module_t ir;
	char error[512];
	assert(tree && asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	generic = fixture_declaration(tree, "ShapeOuter");
	assert(generic);
	if(failure_kind == 0) {
		replace_fixture_field_actual(tree, "BoundBodyUse", "first", "RootIEs");
	} else if(failure_kind == 1) {
		actual_ref = fixture_specialization_actual(generic, "BodySetB");
		assert(actual_ref);
		actual_ref->ref_expr = fixture_declaration(tree, "BodySetA");
		assert(actual_ref->ref_expr);
	} else {
		actual_ref = fixture_specialization_actual(generic, "BodySetA");
		assert(actual_ref);
		for(int i = 0; i < generic->specializations.pspecs_count; ++i) {
			asn1p_expr_t *rhs = generic->specializations.pspec[i].rhs_pspecs;
			asn1p_expr_t *parameter = rhs ? TQ_FIRST(&rhs->members) : NULL;
			asn1p_value_t *setting = parameter && parameter->constraints ?
				parameter->constraints->containedSubtype : NULL;
			asn1p_ref_t *r = setting && setting->type == ATV_TYPE &&
				setting->value.v_type ? setting->value.v_type->reference : NULL;
			if(!r && setting && setting->type == ATV_REFERENCED)
				r = setting->value.reference;
			if(!r || r->comp_count != 1 || !r->components ||
				strcmp(r->components[0].name, "BodySetA")) continue;
			specialization = generic->specializations.pspec[i].my_clone;
			body = specialization->reference ?
				specialization->reference->ref_expr : NULL;
			assert(body && body->expr_type == ASN_CONSTR_SEQUENCE);
			TQ_FOR(member, &body->members, next)
				if(member->Identifier && !strcmp(member->Identifier, "value")) break;
			assert(member && member->reference && member->reference->comp_count == 2);
			member->reference->components[1].name[1] = 'X';
			break;
		}
	}
	assert(asn1typed_extract_message(tree, "ParameterizedReferenceB7A",
		"BodyUseMessage", &ir, error, sizeof(error)) != 0);
	assert(error[0] != '\0');
	if(failure_kind == 0)
		assert(strstr(error, "expected one semantic specialization match, found 0"));
	else if(failure_kind == 1)
		assert(strstr(error, "expected one semantic specialization match, found 2"));
	else
		assert(strstr(error, "malformed or unsupported specialized class-field reference"));
	assert(ir.source_name == NULL && ir.bound_instances == NULL &&
		ir.bound_instance_count == 0);
	asn1typed_module_clear(&ir);
	asn1typed_module_clear(&ir);
	asn1p_delete(tree);
}

static void
check_sequence_extensibility(void) {
	static const char source[] =
		"SequenceExtensibility DEFINITIONS ::= BEGIN\n"
		"ClosedSequence ::= SEQUENCE {\n"
		"  alpha INTEGER,\n"
		"  beta BOOLEAN\n"
		"}\n"
		"OpenSequence ::= SEQUENCE {\n"
		"  alpha INTEGER,\n"
		"  beta BOOLEAN,\n"
		"  ...\n"
		"}\n"
		"END\n";
	asn1p_t *tree = asn1p_parse_buffer(source, -1,
		"sequence-extensibility.asn", 1, A1P_NOFLAGS);
	asn1typed_module_t ir;
	asn1typed_type_t *closed, *open;
	char error[256];
	unsigned i;
	assert(tree != NULL);
	assert(asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	assert(asn1typed_extract_module(tree, "SequenceExtensibility", &ir,
		error, sizeof(error)) == 0);
	asn1p_delete(tree);
	closed = find_type(&ir, "ClosedSequence");
	open = find_type(&ir, "OpenSequence");
	assert(closed && closed->kind == ASN1TYPED_TYPE_SEQUENCE);
	assert(open && open->kind == ASN1TYPED_TYPE_SEQUENCE);
	assert(!closed->is_extensible && open->is_extensible);
	assert(closed->field_count == 2 && open->field_count == 2);
	for(i = 0; i < 2; ++i) {
		asn1typed_type_t *types[] = { closed, open };
		size_t j;
		for(j = 0; j < sizeof(types) / sizeof(types[0]); ++j) {
			asn1typed_field_t *field = &types[j]->fields[i];
			unsigned expected_line = (j == 0 ? 3 : 7) + i;
			assert(!strcmp(field->source_name, i == 0 ? "alpha" : "beta"));
			assert(field->type.kind == ASN1TYPED_REF_PRIMITIVE);
			assert(field->type.primitive_kind == (i == 0 ?
				ASN1TYPED_PRIMITIVE_INTEGER : ASN1TYPED_PRIMITIVE_BOOLEAN));
			assert(field->presence == ASN1TYPED_PRESENCE_MANDATORY);
			assert(field->location.file && field->location.file[0]);
			assert(field->location.line == expected_line);
		}
	}
	asn1typed_module_clear(&ir);
}

static void
expect_bad_sequence_marker_shape(int second_marker) {
	static const char source[] =
		"SequenceExtensibility DEFINITIONS ::= BEGIN\n"
		"OpenSequence ::= SEQUENCE { alpha INTEGER, beta BOOLEAN, ... }\n"
		"END\n";
	asn1p_t *tree = asn1p_parse_buffer(source, -1,
		"bad-sequence-extensibility.asn", 1, A1P_NOFLAGS);
	asn1p_expr_t *decl, *alpha, *beta, *marker;
	asn1typed_module_t ir;
	char error[256];
	assert(tree != NULL);
	assert(asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	decl = fixture_declaration(tree, "OpenSequence");
	assert(decl != NULL);
	alpha = TQ_FIRST(&decl->members);
	assert(alpha != NULL);
	beta = TQ_NEXT(alpha, next);
	assert(beta != NULL);
	marker = TQ_NEXT(beta, next);
	assert(marker != NULL && marker->expr_type == A1TC_EXTENSIBLE);
	if(second_marker) {
		beta->expr_type = A1TC_EXTENSIBLE;
	} else {
		/* Move the existing marker between alpha and beta. */
		TQ_NEXT(alpha, next) = marker;
		TQ_NEXT(marker, next) = beta;
		TQ_NEXT(beta, next) = NULL;
		decl->members.tq_head = alpha;
		decl->members.tq_tail = &TQ_NEXT(beta, next);
	}
	memset(&ir, 0, sizeof(ir));
	assert(asn1typed_extract_module(tree, "SequenceExtensibility", &ir,
		error, sizeof(error)) == -1);
	assert(error[0] != '\0');
	assert(strstr(error, second_marker ? "multiple SEQUENCE extension markers" :
		"SEQUENCE component after extension marker") != NULL);
	assert(ir.source_name == NULL && ir.types == NULL && ir.type_count == 0);
	asn1typed_module_clear(&ir);
	asn1typed_module_clear(&ir);
	asn1p_delete(tree);
}

int
main(void) {
	asn1p_t *tree = asn1p_parse_file(T2_FIXTURE, A1P_NOFLAGS);
	asn1typed_module_t ir;
	asn1typed_type_t *type;
	char error[256];
	const char unsupported[] = "Unsupported DEFINITIONS ::= BEGIN\n"
		"Bad ::= CHOICE { a REAL }\nEND\n";
	const char bad_builtin[] = "BadFields DEFINITIONS ::= BEGIN\n"
		"Bad ::= SEQUENCE { data REAL }\nEND\n";
	const char default_value[] = "DefaultTest DEFINITIONS ::= BEGIN\n"
		"WithDefault ::= SEQUENCE { value INTEGER DEFAULT 1 }\nEND\n";
	const char unresolved[] = "Unresolved DEFINITIONS ::= BEGIN\n"
		"Target ::= INTEGER\nBad ::= SEQUENCE { value Target }\nEND\n";
	const char malformed_choice[] = "BadChoice DEFINITIONS ::= BEGIN\n"
		"Label ::= UTF8String\nBad ::= CHOICE { first BOOLEAN, second Label }\nEND\n";
	size_t i;
	const char *items[] = { "v32", "v64", "v128", "v256" };
	check_enumerated_extensibility();
	check_visible_string_size();
	check_integer_value_range();
	check_integer_permitted_value_sets();
	check_integer_singletons();
	check_opaque_contents_compatibility();
	check_octet_string_size();
	check_extensible_exact_size();
	check_inline_visible_constraints();
	check_inline_bit_string_field_size();
	check_inline_bit_string_choice_size();
	check_named_bit_string_rejected();
	check_named_bit_string_one_size();
	expect_bad_enum_marker_shape(1);
	expect_bad_enum_marker_shape(0);
	expect_bad_enum_post_marker_child();
	check_parameterized_reference_identity();
	check_bound_instance_rejects_invalid_keys();
	check_parameterized_sequence_field();
	expect_bad_parameterized_actual(0); /* unresolved object set */
	expect_bad_parameterized_actual(1); /* resolves to a type, not a set */
	expect_bad_parameterized_actual(2); /* unsupported setting representation */
	check_parameterized_closure_rejected();
	check_sequence_extensibility();
	expect_bad_sequence_marker_shape(1);
	expect_bad_sequence_marker_shape(0);
	assert(tree != NULL);
	assert(asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	assert(asn1typed_extract_module(tree, "OrdinaryTypes", &ir,
		error, sizeof(error)) == 0);
	assert(ir.type_count == 10);
	assert(strcmp(ir.source_name, "OrdinaryTypes") == 0);
	assert(ir.location.file && ir.location.file[0]);
	assert(ir.location.line > 0);

	/* Destroy the parser/fixer tree before inspecting any extracted data. */
	asn1p_delete(tree);
	assert(strcmp(ir.types[0].identity.module, "OrdinaryTypes") == 0);
	type = find_type(&ir, "PersonName");
	assert(type && type->kind == ASN1TYPED_TYPE_PRIMITIVE);
	assert(type->primitive_kind == ASN1TYPED_PRIMITIVE_UTF8_STRING);
	type = find_type(&ir, "Age");
	assert(type && type->kind == ASN1TYPED_TYPE_PRIMITIVE);
	assert(type->primitive_kind == ASN1TYPED_PRIMITIVE_INTEGER);
	type = find_type(&ir, "Enabled");
	assert(type && type->kind == ASN1TYPED_TYPE_PRIMITIVE);
	assert(type->primitive_kind == ASN1TYPED_PRIMITIVE_BOOLEAN);
	type = find_type(&ir, "DisplayName");
	assert(type && type->kind == ASN1TYPED_TYPE_PRIMITIVE);
	assert(strcmp(type->identity.module, "OrdinaryTypes") == 0);
	assert(strcmp(type->identity.source_name, "DisplayName") == 0);
	assert(type->primitive_kind == ASN1TYPED_PRIMITIVE_PRINTABLE_STRING);

	type = find_type(&ir, "Person");
	assert(type && type->kind == ASN1TYPED_TYPE_SEQUENCE);
	assert(type->field_count == 4);
	assert(strcmp(type->fields[0].source_name, "name") == 0);
	assert(type->fields[0].type.kind == ASN1TYPED_REF_NAMED);
	assert(strcmp(type->fields[0].type.module, "OrdinaryTypes") == 0);
	assert(strcmp(type->fields[0].type.source_name, "PersonName") == 0);
	assert(type->fields[0].presence == ASN1TYPED_PRESENCE_MANDATORY);
	assert(strcmp(type->fields[1].source_name, "age") == 0);
	assert(strcmp(type->fields[1].type.source_name, "Age") == 0);
	assert(type->fields[1].presence == ASN1TYPED_PRESENCE_OPTIONAL);
	assert(strcmp(type->fields[2].source_name, "enabled") == 0);
	assert(strcmp(type->fields[2].type.source_name, "Enabled") == 0);
	assert(type->fields[2].presence == ASN1TYPED_PRESENCE_MANDATORY);
	assert(strcmp(type->fields[3].source_name, "rawCount") == 0);
	assert(type->fields[3].type.kind == ASN1TYPED_REF_PRIMITIVE);
	assert(type->fields[3].type.primitive_kind == ASN1TYPED_PRIMITIVE_INTEGER);
	assert(type->fields[3].presence == ASN1TYPED_PRESENCE_MANDATORY);
	for(i = 0; i < type->field_count; ++i) {
		assert(type->fields[i].location.file && type->fields[i].location.file[0]);
		assert(type->fields[i].location.line > 0);
	}

	type = find_type(&ir, "PersonList");
	assert(type && type->kind == ASN1TYPED_TYPE_SEQUENCE_OF);
	assert(type->element_type.kind == ASN1TYPED_REF_NAMED);
	assert(strcmp(type->element_type.module, "OrdinaryTypes") == 0);
	assert(strcmp(type->element_type.source_name, "Person") == 0);
	type = find_type(&ir, "BoundedPersonList");
	assert(type && type->kind == ASN1TYPED_TYPE_SEQUENCE_OF);
	assert(strcmp(type->element_type.source_name, "Person") == 0);
	type = find_type(&ir, "SimpleChoice");
	assert(type && type->kind == ASN1TYPED_TYPE_CHOICE);
	assert(type->alternative_count == 2);
	assert(strcmp(type->alternatives[0].source_name, "label") == 0);
	assert(type->alternatives[0].type_ref.kind == ASN1TYPED_REF_NAMED);
	assert(strcmp(type->alternatives[0].type_ref.module, "OrdinaryTypes") == 0);
	assert(strcmp(type->alternatives[0].type_ref.source_name, "LabelText") == 0);
	assert(strcmp(type->alternatives[1].source_name, "flag") == 0);
	assert(type->alternatives[1].type_ref.kind == ASN1TYPED_REF_PRIMITIVE);
	assert(type->alternatives[1].type_ref.primitive_kind == ASN1TYPED_PRIMITIVE_BOOLEAN);
	assert(type->alternatives[0].location.file && type->alternatives[0].location.line > 0);
	assert(type->alternatives[1].location.file && type->alternatives[1].location.line > 0);

	type = find_type(&ir, "PagingDRX");
	assert(type && type->kind == ASN1TYPED_TYPE_ENUMERATED);
	assert(!type->is_extensible);
	assert(type->enum_item_count == sizeof(items) / sizeof(items[0]));
	for(i = 0; i < type->enum_item_count; ++i) {
		assert(strcmp(type->enum_items[i].source_name, items[i]) == 0);
		assert(type->enum_items[i].location.line > 0);
	}

	asn1typed_module_clear(&ir);
	tree = asn1p_parse_buffer(unsupported, -1, "unsupported.asn", 1,
		A1P_NOFLAGS);
	assert(tree != NULL);
	assert(asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	assert(asn1typed_extract_module(tree, "Unsupported", &ir,
		error, sizeof(error)) != 0);
	assert(error[0] != '\0');
	assert(ir.source_name == NULL && ir.types == NULL);
	asn1p_delete(tree);

	expect_rejected(bad_builtin, "BadFields");
	expect_rejected(default_value, "DefaultTest");
	/* A valid first alternative followed by a broken one exercises partial
	 * CHOICE construction cleanup. */
	tree = asn1p_parse_buffer(malformed_choice, -1, "bad-choice.asn", 1,
		A1P_NOFLAGS);
	assert(tree != NULL);
	assert(asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	{
		asn1p_module_t *module = TQ_FIRST(&tree->modules);
		asn1p_expr_t *decl;
		asn1p_expr_t *alternative;
		assert(module != NULL);
		for(decl = TQ_FIRST(&module->members); decl;
			decl = TQ_NEXT(decl, next))
			if(decl->Identifier && !strcmp(decl->Identifier, "Bad")) break;
		assert(decl != NULL);
		alternative = TQ_FIRST(&decl->members);
		assert(alternative != NULL);
		alternative->Identifier = NULL;
	}
	assert(asn1typed_extract_module(tree, "BadChoice", &ir,
		error, sizeof(error)) != 0);
	assert(strstr(error, "unnamed CHOICE alternative") != NULL);
	assert_ir_cleared(&ir);
	asn1p_delete(tree);
	/* Fail after one owned alternative when its named reference is unresolved. */
	tree = asn1p_parse_buffer(malformed_choice, -1, "bad-choice.asn", 1,
		A1P_NOFLAGS);
	assert(tree != NULL);
	assert(asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	{
		asn1p_module_t *module = TQ_FIRST(&tree->modules);
		asn1p_expr_t *decl;
		asn1p_expr_t *alternative;
		assert(module != NULL);
		for(decl = TQ_FIRST(&module->members); decl;
			decl = TQ_NEXT(decl, next))
			if(decl->Identifier && !strcmp(decl->Identifier, "Bad")) break;
		assert(decl != NULL);
		alternative = TQ_FIRST(&decl->members);
		assert(alternative != NULL);
		alternative = TQ_NEXT(alternative, next);
		assert(alternative && alternative->reference);
		alternative->reference->ref_expr = NULL;
	}
	assert(asn1typed_extract_module(tree, "BadChoice", &ir,
		error, sizeof(error)) != 0);
	assert(strstr(error, "unresolved CHOICE alternative") != NULL);
	assert_ir_cleared(&ir);
	asn1p_delete(tree);

	/* Simulate a fixed-tree reference whose semantic target is unavailable. */
	tree = asn1p_parse_buffer(unresolved, -1, "unresolved-t2.asn", 1,
		A1P_NOFLAGS);
	assert(tree != NULL);
	assert(asn1f_process(tree, A1F_NOFLAGS, NULL) >= 0);
	{
		asn1p_module_t *module = TQ_FIRST(&tree->modules);
		asn1p_expr_t *decl;
		asn1p_expr_t *field;
		assert(module != NULL);
		for(decl = TQ_FIRST(&module->members); decl;
			decl = TQ_NEXT(decl, next))
			if(decl->Identifier && !strcmp(decl->Identifier, "Bad")) break;
		assert(decl != NULL);
		field = TQ_FIRST(&decl->members);
		assert(field && field->reference);
		field->reference->ref_expr = NULL;
	}
	assert(asn1typed_extract_module(tree, "Unresolved", &ir,
		error, sizeof(error)) != 0);
	assert(error[0] != '\0');
	assert_ir_cleared(&ir);
	asn1p_delete(tree);
	puts("T2 ordinary ASN.1 extraction: PASS (IR valid after parser tree destruction)");
	check_asn1typed_ioc();
	check_asn1typed_multimodule();
	check_inline_enumerated_fields();
	check_inline_integer_choice_ranges();
	check_bound_instance_body_attachment();
	check_bound_specialization_materialization();
	check_sequence_of_bound_specialization();
	check_sequence_of_bound_element_failure();
	check_bound_specialization_failure_atomicity(0); /* zero semantic matches */
	check_bound_specialization_failure_atomicity(1); /* ambiguous semantic match */
	check_bound_specialization_failure_atomicity(2); /* partial body conversion */
	return 0;
}
