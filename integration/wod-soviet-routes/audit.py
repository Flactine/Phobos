"""Audit generated INI graph, route isolation, references and native AI invariants."""
import argparse
import collections
import importlib.util
import itertools
import json
import re
from pathlib import Path

from generate import Compiler, csv, parse, read


def audit(game, dictionary, output, report=None):
    report = output if report is None else report
    report.mkdir(parents=True, exist_ok=True)
    compiler = Compiler(game, dictionary).compile()
    rules = parse(read(output / 'wod-soviet-routes.ini'))
    include = parse(read(output / 'wod-soviet-teams.ini'))
    # Native INI entry hashes preserve spelling, too. A case-folding audit alone
    # would miss AUTOCREATE/Autocreate and TASKFORCE/TaskForce failures.
    exact = {}
    for raw in read(output / 'wod-soviet-teams.ini').splitlines():
        if raw.startswith('['):
            current = raw[1:raw.index(']')]
            exact.setdefault(current, {})
        elif '=' in raw and not raw.startswith(';'):
            key, value = raw.split('=', 1)
            exact[current][key] = value
    for team, properties in compiler.teams.items():
        assert exact[team]['Autocreate'] == 'no', team
        if team not in compiler.ai:
            assert exact[team]['TaskForce'] and exact[team]['Script'] and exact[team]['Max']
    for entries in (compiler.teams, compiler.forces, compiler.scripts):
        for section, properties in entries.items():
            for key in properties:
                assert compiler.native_keys.get(key.upper(), key) in exact[section]
    native_sections = {m[1] for m in re.finditer(r'(?m)^\[([^\]]+)\]', read(game / 'aimd.ini'))}
    native_sections.update(exact)
    for section, properties in compiler.teams.items():
        assert section in native_sections
        if 'TASKFORCE' in properties:
            assert properties['TASKFORCE'] in native_sections
            assert properties['SCRIPT'] in native_sections
    # Assert candidate files exactly correspond to the compiled configuration.
    for trigger, binding in compiler.bindings.items():
        assert rules[trigger]['CONDITIONS'] == binding['Conditions']
    assert set(rules['SUBTYPE'].values()) == set(compiler.nodes)
    assert set(rules['CONDITIONS'].values()) == compiler.roots
    for node in compiler.nodes.values():
        assert node['Type'] in ('All', 'Any', 'Not', 'Count', 'TechRoute', 'SuperWeapon')
        for child in csv(node.get('Subtype', '')):
            assert child in compiler.nodes
        if node['Type'] == 'Count':
            assert node['Object'] in compiler.registered
    # Abstract truth sets: Count and charge predicates may take either value,
    # including captured enemy tech. Route truth remains exact. This verifies
    # that no possible primary/secondary count can defeat route isolation.
    def possible(node, route):
        p = compiler.nodes[node]
        if p['Type'] in ('All', 'Any'):
            children = [possible(x, route) for x in csv(p['Subtype'])]
            fn = all if p['Type'] == 'All' else any
            return {fn(values) for values in itertools.product(*children)}
        if p['Type'] == 'Not':
            return {not x for x in possible(p['Subtype'], route)}
        if p['Type'] == 'TechRoute':
            return {route == p['Route']}
        if p['Type'] == 'Count' and p['Operator'] == '>=' and float(p['Value']) == 0:
            return {True}
        return {False, True}
    combinations, counters, early_rejections = 0, 0, 0
    for change in compiler.changes:
        trigger = change['trigger']
        node = compiler.bindings[trigger]['Conditions']
        for route in compiler.routes:
            can_pass = True in possible(node, route)
            assert can_pass == (route in change['routes']), (trigger, route, can_pass, change['routes'])
            if can_pass:
                owned = {form for b in compiler.routes[route] for form in compiler.forms(b)}
                for unit in change['units']:
                    assert compiler.route_compatible(unit, route), (trigger, unit, route)
                    assert compiler.evaluate(compiler.product(unit), route, owned), (trigger, unit, route)
            combinations += 1
        if change['generic']:
            fields = compiler.ai['AITRIGGERTYPES'][trigger].split(',')
            original = compiler.original(fields)
            # Other countries' original primary condition, including absence
            # of targets and exact threshold boundaries, is unchanged.
            for amount in (0, 1, 2, 3, 4, 5, 10):
                owned = {x: amount for x in compiler.registered}
                result = compiler.evaluate(node, None, owned, owned, owned)
                expected = compiler.evaluate(original, None, owned, owned, owned)
                assert result == expected, (trigger, amount)
                counters += 1
            assert compiler.bindings[trigger]['RespectTechLevel'] == 'no'
        for route in change['routes']:
            early = {'NACNST', 'NAPOWR', 'NAHAND', 'NAREFN', 'NAWEAP', 'NAAIRB', 'NAYARD'}
            if any(not compiler.evaluate(compiler.product(u), route, early) for u in change['units']):
                assert not compiler.evaluate(node, route, early)
                early_rejections += 1
    ai = {k: dict(v) for k, v in compiler.ai.items()}
    for section, properties in include.items():
        ai.setdefault(section, {}).update(properties)
    for table in ('TEAMTYPES', 'TASKFORCES', 'SCRIPTTYPES'):
        values = list(ai[table].values())
        assert len(values) == len(set(values)), table
        assert all(x.upper() in ai for x in values), table
    for team, properties in compiler.teams.items():
        if team not in compiler.ai:
            units = compiler.units(team)
            if any(u == 'SAPC' for n,u in units):
                capacity = sum(n * int(compiler.rules[u]['PASSENGERS']) for n,u in units if u == 'SAPC')
                payload = sum(n * float(compiler.rules[u].get('SIZE', '1')) for n,u in units if u != 'SAPC')
                assert payload <= capacity, (team, payload, capacity)
    for change in compiler.changes:
        if 'ELECTRIC' in change['routes']:
            for team in (change['primary'], change['secondary']):
                if team.upper() == '<NONE>':
                    continue
                script = ai[team.upper()]['SCRIPT'].upper()
                assert not any(v.split(',')[0] == '55' for k,v in ai[script].items() if k.isdigit()), change['trigger']
    for trigger, value in ai['AITRIGGERTYPES'].items():
        fields = value.split(',')
        assert len(fields) == 18, trigger
        for index in (1, 14):
            team = fields[index].upper()
            if team == '<NONE>':
                continue
            assert team in ai and team in {x.upper() for x in ai['TEAMTYPES'].values()}
            assert ai[team]['TASKFORCE'].upper() in ai
            assert ai[team]['SCRIPT'].upper() in ai
            assert 1 <= int(ai[team]['MAX']) <= 4
        base, low, high = map(float, fields[7:10])
        assert low <= base <= high
    # Verify every automatic Soviet roster recruitable by Russians is closed,
    # including unused legacy teams outside the trigger traversal.
    auto_bypasses = []
    for team in ai['TEAMTYPES'].values():
        units = [u for n, u in compiler.units(team.upper())]
        if units and any(compiler.base(u) in compiler.dictionary and compiler.dictionary[compiler.base(u)]['sheet'].startswith('苏军') for u in units) \
                and all(compiler.house_ok(u) for u in units):
            if ai[team.upper()].get('AUTOCREATE', '').lower() == 'yes':
                auto_bypasses.append(team)
    assert not auto_bypasses, auto_bypasses
    # Run the game's mandatory audit against the merged candidate, with its
    # case-insensitive section lookup normalized to the known registration IDs.
    audit_path = game / '.trae/skills/wod-ai-authoring/scripts/audit_ai.py'
    spec = importlib.util.spec_from_file_location('wod_native_audit', audit_path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    merged = read(game / 'aimd.ini') + '\n' + read(output / 'wod-soviet-teams.ini')
    merged_path = report / 'merged-audit-aimd.ini'
    merged_path.write_text(merged, encoding='utf-8', newline='\r\n')
    module.AIMD = merged_path
    assert module.main() == 0
    # Verify compilation's maximum graph size, without runtime map/unit scans.
    def reachable(node, result=None):
        result = set() if result is None else result
        if node in result:
            return result
        result.add(node)
        for child in csv(compiler.nodes[node].get('Subtype', '')):
            reachable(child, result)
        return result
    result = dict(status='passed', bindings=len(compiler.bindings), route_combinations=combinations,
                  other_country_boundary_checks=counters, missing_tech_rejections=early_rejections,
                  automatic_bypasses=0, nodes=len(compiler.nodes),
                  max_unique_nodes_per_root=max(len(reachable(n)) for n in compiler.roots),
                  prerequisite_scan_nodes=0, unreachable=compiler.unreachable,
                  runtime_game_validation='pending')
    (report / 'audit.json').write_text(json.dumps(result, ensure_ascii=False, indent=2), encoding='utf-8')
    print(json.dumps({k:v for k,v in result.items() if k != 'unreachable'}, ensure_ascii=False))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--game', required=True, type=Path)
    parser.add_argument('--dictionary', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path)
    parser.add_argument('--report', type=Path, help='Write audit support files here when inspecting the installed game')
    args = parser.parse_args()
    audit(args.game, args.dictionary, args.output, args.report)
