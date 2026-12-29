"""JSON in which no object names a field twice; what the last one says would win unseen."""
import json


def unique(pairs):
    fields = {}
    for key, value in pairs:
        if key in fields:
            raise ValueError('Duplicate JSON field: ' + key)
        fields[key] = value
    return fields


def loads(data):
    return json.loads(data, object_pairs_hook=unique)
