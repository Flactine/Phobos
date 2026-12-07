"""Compile War of Dawn's current Soviet AI into route-gated INI includes.

Read-only inputs: game rules/aimd and the supplied unit dictionary. Run with
--output outside the game, inspect/audit, then install the two includes.
No unit properties or DLLs are changed. Requires openpyxl for input only.
"""
import argparse
import collections
import hashlib
import json
import re
from pathlib import Path

import openpyxl


def read(path):
    for encoding in ('utf-8-sig', 'gb18030'):
        try:
            return Path(path).read_text(encoding=encoding)
        except UnicodeError:
            pass
    raise ValueError('Unsupported INI encoding')


def csv(value):
    return [v.strip().upper() for v in value.split(',') if v.strip() and v.strip().upper() != '<NONE>']


def parse(text):
    sections = {}
    current = None
    for raw in text.splitlines():
        line = raw.split(';', 1)[0].strip()
        match = re.match(r'^\[([^\]]+)\](?::\[([^\]]+)\])?', line)
        if match:
            current = match[1].upper()
            sections.setdefault(current, {})
            if match[2]:
                sections[current]['$INHERITS'] = match[2].upper()
        elif current and '=' in line:
            key, value = line.split('=', 1)
            sections[current][key.strip().upper()] = value.strip()
    return sections


def load_ini(game, name, ignored=()):
    result, seen = {}, set()
    def load(filename):
        if filename.upper() in seen or filename.lower() in ignored:
            return
        seen.add(filename.upper())
        sections = parse(read(game / filename))
        for section, properties in sections.items():
            result.setdefault(section, {}).update(properties)
        for included in sections.get('$INCLUDE', {}).values():
            load(included)
    load(name)
    def resolve(section, stack=()):
        assert section not in stack, ('Inheritance cycle', section)
        own = result.get(section, {})
        merged = {}
        for parent in reversed(csv(own.get('$INHERITS', ''))):
            merged.update(resolve(parent, stack + (section,)))
        merged.update(own)
        return merged
    return {s: resolve(s) for s in result}


class Compiler:
    def __init__(self, game, dictionary):
        self.rules = load_ini(game, 'rulesmd.ini', ('wod-soviet-routes.ini',))
        self.ai = load_ini(game, 'aimd.ini', ('wod-soviet-teams.ini',))
        self.native_keys = {}
        for raw in read(game / 'aimd.ini').splitlines():
            if '=' in raw and not raw.lstrip().startswith(';'):
                key = raw.split('=', 1)[0].strip()
                self.native_keys.setdefault(key.upper(), key)
        self.dictionary = {}
        book = openpyxl.load_workbook(dictionary, read_only=True, data_only=True)
        for sheet in book:
            for row in list(sheet.values)[1:]:
                if len(row) > 4 and row[1]:
                    self.dictionary[str(row[1]).upper()] = dict(name=row[0], owner=row[4], sheet=sheet.title)
        book.close()
        self.nodes, self.roots, self.bindings = {}, set(), {}
        self.teams, self.forces, self.scripts, self.triggers = {}, {}, {}, {}
        self.team_cache, self.changes, self.disabled = {}, [], []
        self.unreachable = []
        self.registries = {s: {} for s in ('TEAMTYPES', 'TASKFORCES', 'SCRIPTTYPES')}
        self.groups = {k: csv(v) for k, v in self.rules.get('GENERICPREREQUISITES', {}).items()}
        for group in ('POWER', 'FACTORY', 'BARRACKS', 'RADAR', 'TECH', 'PROC'):
            self.groups[group] = csv(self.rules['GENERAL'].get('PREREQUISITE' + group, ''))
        self.groups['PROC'] += csv(self.rules['GENERAL'].get('PREREQUISITEPROCALTERNATE', ''))
        self.routes = {route: set(csv(self.rules[route]['BUILDINGS'])) for route in ('ELECTRIC', 'INDUSTRY')}
        # User correction takes precedence over the dictionary: NARADR is shared.
        self.routes['ELECTRIC'].add('NARADR')
        self.routes['INDUSTRY'].add('NARADR')
        self.registered = {v.upper() for section in ('INFANTRYTYPES', 'VEHICLETYPES', 'AIRCRAFTTYPES', 'BUILDINGTYPES')
                           for v in self.rules.get(section, {}).values()}
        self.route_nodes = {r: self.node(Type='TechRoute', House='Self', Route=r) for r in self.routes}
        self.any_route = self.combine('Any', self.route_nodes.values())
        self.no_route = self.negate(self.any_route)
        self.true = self.count('NACNST', '>=', 0)
        self.false = self.negate(self.true)

    def node(self, **properties):
        encoded = json.dumps(properties, sort_keys=True, separators=(',', ':')).encode()
        name = 'WSR_N' + hashlib.sha256(encoded).hexdigest()[:16].upper()
        assert name not in self.rules or name in self.nodes
        assert name not in self.nodes or self.nodes[name] == properties
        self.nodes[name] = properties
        return name

    def combine(self, kind, children):
        children = list(dict.fromkeys(children))
        if len(children) == 1:
            return children[0]
        if not children:
            return self.true if kind == 'All' else self.false
        return self.node(Type=kind, Subtype=','.join(children))

    def negate(self, child):
        return self.node(Type='Not', Subtype=child)

    def count(self, obj, operator='>=', value=1, house='Self'):
        assert obj in self.registered if hasattr(self, 'registered') else True
        return self.node(Type='Count', House=house, Object=obj, Operator=operator, Value=str(value))

    def forms(self, obj):
        visited = set()
        def visit(current):
            if current in visited:
                return
            visited.add(current)
            for key in ('PLACEBUILDING.ONLAND', 'PLACEBUILDING.ONWATER'):
                for form in csv(self.rules.get(current, {}).get(key, '')):
                    visit(form)
        visit(obj)
        return sorted(visited)

    def prerequisite_atom(self, obj, stack=()):
        assert obj not in stack, ('Generic prerequisite cycle', obj)
        if obj in self.groups:
            return self.combine('Any', [self.prerequisite_atom(x, stack + (obj,)) for x in self.groups[obj]])
        return self.combine('Any', [self.count(x) for x in self.forms(obj)])

    def base(self, unit):
        # These production-compatible AI variants intentionally use CAMISC03.
        # Gate them by their dictionary product's tech, never by that dummy.
        if '_AI' in unit and unit.split('_AI')[0] in self.dictionary:
            return unit.split('_AI')[0]
        return unit

    def product(self, unit):
        unit = self.base(unit)
        properties = self.rules[unit]
        unsupported = [k for k in properties if k.startswith('PREREQUISITE.')
                       and k not in ('PREREQUISITE.NEGATIVE', 'PREREQUISITE.REQUIREDTHEATERS')]
        assert not unsupported, (unit, unsupported)
        children = [self.prerequisite_atom(x) for x in csv(properties.get('PREREQUISITE', ''))]
        children += [self.negate(self.prerequisite_atom(x)) for x in csv(properties.get('PREREQUISITE.NEGATIVE', ''))]
        return self.combine('All', children)

    def allowed(self, unit):
        item = self.dictionary.get(self.base(unit))
        assert item and item['sheet'].startswith('苏军'), ('No Soviet dictionary entry', unit)
        owner = item['owner'] or ''
        if owner == '通用' or '苏维埃俄罗斯' in owner:
            if '工业线' in owner and '苏维埃俄罗斯（工业线）' in owner:
                return {'INDUSTRY'}
            if '电磁线' in owner and '苏维埃俄罗斯（电磁线）' in owner:
                return {'ELECTRIC'}
            return set(self.routes)
        return set()

    def units(self, team):
        properties = dict(self.ai.get(team, {}))
        properties.update(self.teams.get(team, {}))
        force = self.forces.get(properties.get('TASKFORCE', '').upper(),
                                self.ai.get(properties.get('TASKFORCE', '').upper(), {}))
        return [(int(value.split(',')[0]), value.split(',')[1].strip().upper())
                for key, value in force.items() if key.isdigit()]

    def house_ok(self, unit):
        p = self.rules[unit]
        required, forbidden = csv(p.get('REQUIREDHOUSES', '')), csv(p.get('FORBIDDENHOUSES', ''))
        return (not required or bool({'RUSSIANS', 'NOD'} & set(required))) and not ({'RUSSIANS', 'NOD'} & set(forbidden))

    def route_compatible(self, unit, route):
        return route in self.allowed(unit) and self.house_ok(unit)

    def original(self, fields, route=None):
        condition, obj = int(fields[4]), fields[5].upper()
        if condition == -1:
            return self.true
        if condition in (0, 1, 7):
            # Some old LBD/TTNK triggers use the industrial NATECH/NARADR.
            # Rebase this self-tech gate for the electromagnetic version only.
            if route == 'ELECTRIC' and condition == 1 and obj in ('NATECH', 'NACTC', 'NAINDP'):
                obj = 'CAEMPT'
            raw = bytes.fromhex(fields[6])
            value = int.from_bytes(raw[:4], 'little', signed=True)
            operator = ('<', '<=', '==', '>=', '>', '!=')[int.from_bytes(raw[4:8], 'little')]
            return self.count(obj, operator, value, {0: 'Enemy', 1: 'Self', 7: 'Neutral'}[condition])
        if condition == 5:
            ready = float(self.rules['GENERAL']['AIMINORSUPERREADYPERCENT'].rstrip('%'))
            if '%' not in self.rules['GENERAL']['AIMINORSUPERREADYPERCENT']:
                ready *= 100
            return self.node(Type='SuperWeapon', House='Self', Object='IronCurtainSpecial', Operator='>=', Value=str(ready))
        raise ValueError(('Unsupported native condition', condition))

    def register(self, table, section, properties, target):
        assert len(section.encode('ascii')) < 32 and section not in self.ai
        if section in target:
            assert target[section] == properties
            return
        target[section] = properties
        keys = [int(k) for k in self.ai[table] if k.isdigit()]
        keys += list(self.registries[table])
        self.registries[table][max(keys) + 1] = section

    def clone_team(self, team, route):
        cache = (team, route)
        if cache in self.team_cache:
            return self.team_cache[cache]
        # Deliberate role substitutions for the old mixed task forces.
        replacement = ({'BM13': 'V3', 'LBD': 'SHK', 'TTNK': 'HTNKMP'} if route == 'INDUSTRY' else
                       {'V3': 'BM13', 'APOC': 'TTNK', 'SHK': 'LBD', 'YURI2': 'LBD',
                        'HTNKMP': 'TTNK', 'BMP3': 'HTK'})
        changed = collections.OrderedDict()
        for number, unit in self.units(team):
            new = replacement.get(unit, unit)
            assert self.route_compatible(new, route), (team, route, new)
            changed[new] = changed.get(new, 0) + number
        if 'SAPC' in changed:
            capacity = int(self.rules['SAPC']['PASSENGERS']) * changed['SAPC']
            def size(unit):
                return int(float(self.rules[unit].get('SIZE', '1')))
            while sum(n * size(u) for u, n in changed.items() if u != 'SAPC') > capacity:
                reducible = [u for u, n in changed.items() if u != 'SAPC' and n > 1]
                assert reducible, ('Transport cannot retain one of each payload role', team, route)
                unit = max(reducible, key=lambda u: changed[u] * size(u))
                changed[unit] -= 1
        digest = hashlib.sha256((team + route).encode()).hexdigest()[:12].upper()
        source_force = self.ai[team]['TASKFORCE'].upper()
        force_digest = hashlib.sha256((source_force + route).encode()).hexdigest()[:12].upper()
        tf, tm = 'WSR_F' + force_digest, 'WSR_T' + digest
        force = {'NAME': route.title() + ' ' + self.ai[source_force].get('NAME', source_force), 'GROUP': '-1'}
        force.update({str(i): str(number) + ',' + unit for i, (unit, number) in enumerate(changed.items())})
        assert len(changed) <= 6
        self.register('TASKFORCES', tf, force, self.forces)
        properties = dict(self.ai[team])
        properties.update(NAME=force['NAME'], TASKFORCE=tf, AUTOCREATE='no', PREBUILD='no', REINFORCE='no')
        if route == 'ELECTRIC':
            properties['SCRIPT'] = self.electric_script(properties['SCRIPT'].upper())
        self.register('TEAMTYPES', tm, properties, self.teams)
        self.team_cache[cache] = tm
        return tm

    def electric_script(self, script):
        original = self.ai[script]
        steps = [v for k, v in original.items() if k.isdigit()]
        if not any(v.split(',')[0] == '55' for v in steps):
            return script
        # The old electromagnetic demo/armor scripts waited for an industrial
        # Iron Curtain. Remove that instruction, retain attack target/order.
        assert not any(v.split(',')[0] == '6' for v in steps), ('Script jump requires remapping', script)
        name = 'WSR_S' + hashlib.sha256(script.encode()).hexdigest()[:12].upper()
        values = {'NAME': 'EM ' + original.get('NAME', script)}
        values.update({str(i): value for i, value in enumerate(v for v in steps if v.split(',')[0] != '55')})
        self.register('SCRIPTTYPES', name, values, self.scripts)
        return name

    def max_tech(self, fields):
        return max([int(fields[3])] + [max(0, int(self.rules[unit].get('TECHLEVEL', '0')))
                   for team in (fields[1].upper(), fields[14].upper()) if team != '<NONE>'
                   for number, unit in self.units(team)])

    def bind(self, trigger, fields, routes, generic=False):
        teams = [x.upper() for x in (fields[1], fields[14]) if x.upper() != '<NONE>']
        units = sorted({u for t in teams for n, u in self.units(t)})
        branches = []
        feasible = []
        for route in sorted(routes):
            owned = {form for building in self.routes[route] for form in self.forms(building)}
            unavailable = [u for u in units if not self.evaluate(self.product(u), route, owned)]
            if unavailable:
                self.unreachable.append(dict(trigger=trigger, route=route, units=unavailable))
                continue
            feasible.append(route)
            # Route is first: inactive routes stop before tech/target checks.
            branches.append(self.combine('All', [self.route_nodes[route], self.original(fields, route)] + [self.product(u) for u in units]))
        root = self.combine('Any', branches)
        if generic:
            # Other Soviet countries keep their original primary condition.
            root = self.combine('Any', [self.combine('All', [self.no_route, self.original(fields)]), root])
        self.roots.add(root)
        self.bindings[trigger] = {'Conditions': root, 'RespectTechLevel': 'no' if generic else 'yes'}
        self.changes.append(dict(trigger=trigger, country=fields[2], routes=feasible, units=units,
                                 primary=fields[1], secondary=fields[14], generic=generic))
        return root

    def evaluate(self, node, route, owned, enemy=None, neutral=None, charge=100):
        p = self.nodes[node]
        kind = p['Type']
        if kind in ('All', 'Any'):
            values = (self.evaluate(x, route, owned, enemy, neutral, charge) for x in csv(p['Subtype']))
            return all(values) if kind == 'All' else any(values)
        if kind == 'Not':
            return not self.evaluate(p['Subtype'], route, owned, enemy, neutral, charge)
        if kind == 'TechRoute':
            return route == p['Route']
        if kind == 'Count':
            subject = {'Self': owned, 'Enemy': enemy or {}, 'Neutral': neutral or {}}[p['House']]
            actual = subject.get(p['Object'], 0) if isinstance(subject, dict) else int(p['Object'] in subject)
        elif kind == 'SuperWeapon':
            actual = charge
        else:
            raise AssertionError(kind)
        value = float(p['Value'])
        return {'>=': actual >= value, '<=': actual <= value, '==': actual == value,
                '>': actual > value, '<': actual < value, '!=': actual != value}[p['Operator']]

    def compile(self):
        for trigger, value in self.ai['AITRIGGERTYPES'].items():
            fields = value.split(',')
            assert len(fields) == 18
            russian = fields[2].upper() == 'RUSSIANS'
            generic = fields[2].upper() == '<ALL>' and fields[12] in ('0', '2')
            if not (russian or generic):
                continue
            teams = {x.upper() for x in (fields[1], fields[14]) if x.upper() != '<NONE>'}
            units = {u for t in teams for n, u in self.units(t)}
            assert units
            allowed = set(self.routes)
            for unit in units:
                allowed &= self.allowed(unit)
            if int(fields[4]) == 5:
                # Iron Curtain remains industrial even when acquired by capture.
                allowed &= {'INDUSTRY'}
            # Keep both industrial SHK and electromagnetic LBD defense/infantry
            # versions of the old cohorts; ALPHA and its NARADR remain shared.
            mixed = not allowed or ('LBD' in units and 'ALPHA' in units)
            if mixed and russian:
                for route in ('INDUSTRY', 'ELECTRIC'):
                    converted = list(fields)
                    for i in (1, 14):
                        if converted[i].upper() != '<NONE>':
                            converted[i] = self.clone_team(converted[i].upper(), route)
                    converted[3] = str(self.max_tech(converted))
                    if route == 'INDUSTRY':
                        key = trigger
                    else:
                        key = 'WSR_E' + hashlib.sha256(trigger.encode()).hexdigest()[:12].upper()
                        assert key not in self.ai
                        converted[0] = 'EM ' + fields[0]
                    self.triggers[key] = ','.join(converted)
                    self.bind(key, converted, {route})
            else:
                adjusted = list(fields)
                if russian and allowed == {'ELECTRIC'}:
                    for i in (1, 14):
                        team = adjusted[i].upper()
                        if team != '<NONE>' and self.electric_script(self.ai[team]['SCRIPT'].upper()) != self.ai[team]['SCRIPT'].upper():
                            adjusted[i] = self.clone_team(team, 'ELECTRIC')
                adjusted[3] = str(self.max_tech(adjusted))
                if adjusted != fields:
                    self.triggers[trigger] = ','.join(adjusted)
                self.bind(trigger, adjusted, allowed, generic)
        # A second T2 rush for Electric, while the existing SHK rush is Industry.
        electric_templates = ['WODR2CRUS-G', 'WDPRUS-G', 'WODSIEGE004-G']
        electric_templates += ['WODSIEG2-' + str(i).zfill(3) + '-G' for i in range(19, 25)]
        for template in electric_templates:
            fields = self.ai['AITRIGGERTYPES'][template].split(',')
            fields[1] = self.clone_team(fields[1].upper(), 'ELECTRIC')
            fields[3] = str(self.max_tech(fields))
            fields[0] = 'EM ' + fields[0]
            key = 'WSR_E' + hashlib.sha256(template.encode()).hexdigest()[:12].upper()
            assert key not in self.triggers
            self.triggers[key] = ','.join(fields)
            self.bind(key, fields, {'ELECTRIC'})
        # New electric specialists use small bounded teams and existing native
        # attack actions. Build-limit-one products receive Max=1 and one member.
        script = 'WSR_ATTACK'
        self.register('SCRIPTTYPES', script, {'NAME': 'Soviet route attack', '0': '54,0', '1': '0,1', '2': '49,0'}, self.scripts)
        for unit, number, weight in (('SICKLE', 3, 400), ('SHKTNK', 1, 500), ('CHITZ', 1, 400)):
            tf, tm, tr = 'WSR_F_' + unit, 'WSR_T_' + unit, 'WSR_G_' + unit
            self.register('TASKFORCES', tf, {'NAME': 'EM ' + unit, 'GROUP': '-1', '0': str(number) + ',' + unit}, self.forces)
            team = dict(self.ai['0CADBA7C-G'])
            team.update(NAME='EM ' + unit, TASKFORCE=tf, SCRIPT=script, MAX='1' if number == 1 else '2',
                        AUTOCREATE='no', PREBUILD='no', REINFORCE='no')
            self.register('TEAMTYPES', tm, team, self.teams)
            fields = ['EM ' + unit, tm, 'Russians', self.rules[unit]['TECHLEVEL'], '1', 'CAEMPT',
                      '0100000003000000000000000000000000000000000000000000000000000000',
                      str(weight), '50', '700', '1', '0', '2', '0', '<none>', '1', '1', '1']
            self.triggers[tr] = ','.join(fields)
            self.bind(tr, fields, {'ELECTRIC'})
        # Shut down native automatic creation for all existing Soviet-member
        # teams that can recruit a complete Russian roster, including orphans.
        self.auto_disabled = []
        for team in self.ai['TEAMTYPES'].values():
            team = team.upper()
            units = [u for n, u in self.units(team)]
            if units and any(self.base(u) in self.dictionary and self.dictionary[self.base(u)]['sheet'].startswith('苏军') for u in units) \
                    and all(self.house_ok(u) for u in units) and self.ai[team].get('AUTOCREATE', '').lower() == 'yes':
                self.teams.setdefault(team, {})['AUTOCREATE'] = 'no'
                self.auto_disabled.append(team)
        return self

    def render(self, output):
        output.mkdir(parents=True, exist_ok=True)
        def section(name, values):
            return '\n[' + name + ']\n' + ''.join(self.native_keys.get(str(k).upper(), str(k)) + '=' + str(v) + '\n' for k, v in values.items())
        rules = '; War of Dawn Soviet route AI. Generated by Lingfengzhiyun awa.\n; Rules include; count predicates do not scan building arrays.\n'
        # Preserve explicit building policy; NARADR is shared by user correction.
        for route in ('ELECTRIC', 'INDUSTRY'):
            buildings = csv(self.rules[route]['BUILDINGS'])
            if 'NARADR' not in buildings:
                buildings.append('NARADR')
            rules += section(route.title(), {'Buildings': ','.join(buildings)})
        rules += section('Conditions', {'WSR_R' + str(i): root for i, root in enumerate(sorted(self.roots))})
        rules += section('Subtype', {'WSR_S' + str(i): node for i, node in enumerate(self.nodes)})
        for node, properties in self.nodes.items():
            rules += section(node, properties)
        for trigger, properties in self.bindings.items():
            rules += section(trigger, properties)
        aimd = '; War of Dawn Soviet route teams. Generated by Lingfengzhiyun awa.\n; AIMD include; retain the original registered teams/scripts for other triggers.\n'
        for registry, entries in self.registries.items():
            aimd += section({'TEAMTYPES': 'TeamTypes', 'TASKFORCES': 'TaskForces', 'SCRIPTTYPES': 'ScriptTypes'}[registry], entries)
        aimd += section('AITriggerTypes', self.triggers)
        for entries in (self.forces, self.scripts, self.teams):
            for name, properties in entries.items():
                aimd += section(name, properties)
        for name, text in (('wod-soviet-routes.ini', rules), ('wod-soviet-teams.ini', aimd)):
            (output / name).write_bytes(text.replace('\n', '\r\n').encode('utf-8'))
        (output / 'manifest.json').write_text(json.dumps(dict(changes=self.changes, auto_disabled=self.auto_disabled, unreachable=self.unreachable,
              routes={k: sorted(v) for k,v in self.routes.items()}, nodes=len(self.nodes), roots=len(self.roots)),
              ensure_ascii=False, indent=2), encoding='utf-8')
        print(json.dumps(dict(bindings=len(self.bindings), new_triggers=sum(k not in self.ai['AITRIGGERTYPES'] for k in self.triggers),
                              new_teams=len(self.registries['TEAMTYPES']), automatic_teams_disabled=len(self.auto_disabled),
                              count_nodes=len(self.nodes)), ensure_ascii=False))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--game', required=True, type=Path)
    parser.add_argument('--dictionary', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path)
    args = parser.parse_args()
    Compiler(args.game, args.dictionary).compile().render(args.output)
