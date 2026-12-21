"""The supervisor cannot change risk limits, credentials, code, or raw history."""
import copy
import math

BOOLS = ('deterministic', 'ai', 'pulse', 'recoil', 'explore', 'ai_priority',
         'tool_market_features', 'tool_skill_memory', 'tool_costs', 'ai_event_driven', 'deterministic_cost_gate')
INTS = {'explore_ms': (15000, 300000), 'cooldown_ms': (1000, 120000), 'max_hold_ms': (30000, 600000)}
NUMBERS = {'min_move_bps': (0, 30), 'ai_confidence_min': (.55, .95), 'memory_weight': (0, 1)}
KNOWLEDGE = {'pulse_threshold': (.1, .95), 'recoil_threshold': (.1, .95), 'fast_ms': (500, 10000),
             'slow_ms': (1000, 120000), 'vol_ms': (1000, 60000), 'pulse_momentum_weight': (0, 1),
             'pulse_pressure_weight': (0, 1), 'explore_size': (.05, .25)}
PROFILES = ('balanced', 'cost_selective', 'trend_following', 'mean_reversion')


def object_schema(properties):
    return dict(type='object', properties=properties, required=list(properties), additionalProperties=False)


def bounded(kind, bounds):
    return dict(type=kind, minimum=bounds[0], maximum=bounds[1])


POLICY_SCHEMA = object_schema({
    'config': object_schema({**{k: {'type': 'boolean'} for k in BOOLS},
                             **{k: bounded('integer', v) for k, v in INTS.items()},
                             **{k: bounded('number', v) for k, v in NUMBERS.items()},
                             'ai_profile': {'type': 'string', 'enum': list(PROFILES)}}),
    'knowledge': object_schema({k: bounded('number', v) for k, v in KNOWLEDGE.items()}),
    'lesson': {'type': 'string', 'maxLength': 800},
})
REVIEW_SCHEMA = object_schema({'action': {'type': 'string', 'enum': ['hold', 'trial']},
                               'summary': {'type': 'string', 'maxLength': 1000}, 'policy': POLICY_SCHEMA})


def validate(policy):
    if not isinstance(policy, dict) or set(policy) != {'config', 'knowledge', 'lesson'}:
        raise ValueError('Invalid policy fields')
    policy=copy.deepcopy(policy)
    c, k = policy['config'], policy['knowledge']
    if isinstance(c,dict):
        c.setdefault('ai_event_driven',False)
        c.setdefault('deterministic_cost_gate',False)
    if not isinstance(c, dict) or set(c) != set(BOOLS) | set(INTS) | set(NUMBERS) | {'ai_profile'}:
        raise ValueError('Invalid configuration fields')
    if not isinstance(k, dict) or set(k) != set(KNOWLEDGE):
        raise ValueError('Invalid knowledge fields')
    if any(type(c[key]) is not bool for key in BOOLS):
        raise ValueError('Invalid boolean')
    for group, bounds, integer in ((c, INTS, True), (c, NUMBERS, False), (k, KNOWLEDGE, False)):
        for key, (low, high) in bounds.items():
            value = group[key]
            if type(value) not in ((int,) if integer else (int, float)) or not math.isfinite(value) or not low <= value <= high:
                raise ValueError('Policy outside allowed bounds: '+key)
    if c['ai_profile'] not in PROFILES or not c['tool_costs']:
        raise ValueError('Invalid skill profile or cost visibility')
    if not (c['ai'] or c['deterministic'] and (c['pulse'] or c['recoil'] or c['explore'])):
        raise ValueError('At least one entry agent and skill must remain enabled')
    if k['slow_ms'] < 2*k['fast_ms'] or abs(k['pulse_momentum_weight']+k['pulse_pressure_weight']-1) > 1e-6:
        raise ValueError('Inconsistent knowledge weights or windows')
    lesson = policy['lesson']
    if not isinstance(lesson, str) or len(lesson.encode()) > 800 or '\x00' in lesson:
        raise ValueError('Invalid memory observation')
    return copy.deepcopy(policy)


def validate_review(response, current, allow_schedule_change=False):
    if not isinstance(response, dict) or set(response) != {'action', 'summary', 'policy'}:
        raise ValueError('Invalid review fields')
    if response['action'] not in ('hold', 'trial') or not isinstance(response['summary'], str) or len(response['summary']) > 1000:
        raise ValueError('Invalid review')
    response=copy.deepcopy(response)
    response['policy']=validate(response['policy'])
    current=validate(current)
    if response['policy']['config'].get('ai_event_driven',False)!=current['config'].get('ai_event_driven',False) and not allow_schedule_change:
        raise ValueError('AI scheduling changes require a verified paired experiment')
    if response['action'] == 'trial':
        changes = sum(response['policy'][group][key] != value
                      for group in ('config', 'knowledge') for key, value in current[group].items())
        # Keep attribution interpretable: at most four knobs in one forward trial.
        if not 1 <= changes <= 4:
            raise ValueError('A trial must change between one and four policy settings')
    return response
