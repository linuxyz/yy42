"""Choose array parameter capabilities for the generated algorithm programs."""
import re


def masked(source):
    # Keep positions stable while excluding strings, characters and comments.
    return re.sub(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'',
                  lambda match: ' ' * len(match[0]), source, flags=re.S)


def closing(source, start, left='(', right=')'):
    depth = 0
    for i in range(start, len(source)):
        if source[i] == left:
            depth += 1
        elif source[i] == right:
            depth -= 1
            if depth == 0:
                return i
    raise ValueError('Unbalanced generated source')


def parts(source, start, end):
    begin = start
    depth = 0
    result = []
    for i in range(start, end):
        if source[i] in '([{':
            depth += 1
        elif source[i] in ')]}':
            depth -= 1
        elif source[i] == ',' and depth == 0:
            result.append((begin, i))
            begin = i+1
    if source[begin:end].strip():
        result.append((begin, end))
    return result


def array_parameters(source):
    """Keep [*] only when a parameter needs outer resize, including callees."""
    code = masked(source)
    functions = []
    for match in re.finditer(r'\bfn\s+(\w+)\s*\(', code):
        opening = match.end()-1
        end = closing(code, opening)
        body = code.find('{', end)
        if body < 0:
            raise ValueError('Generated function has no body')
        body_end = closing(code, body, '{', '}')
        parameters = []
        for start, stop in parts(code, opening+1, end):
            text = code[start:stop]
            parameter = re.fullmatch(r'\s*(const\s+)?([\w.]+)((?:\s*\[[^\]]*\])+)' 
                                     r'\s+(\w+)\s*', text)
            if parameter and parameter[3].lstrip().startswith('[*]'):
                outer = code.index('[', start)
                name = parameter[4]
                resize = bool(re.search(r'(?<![\w.])'+re.escape(name)+r'\s*\.\s*(append|pop)\s*\(',
                                        code[body:body_end]))
                parameters.append({'name': name, 'outer': outer, 'resize': resize})
            else:
                parameters.append(None)
        functions.append({'name': match[1], 'params': parameters,
                          'body': body, 'end': body_end})
    names = {}
    for function in functions:
        names.setdefault(function['name'], []).append(function)
    changed = True
    while changed:
        changed = False
        for function in functions:
            for call in re.finditer(r'\b(\w+)\s*\(', code[function['body']:function['end']]):
                if call[1] not in names:
                    continue
                opening = function['body']+call.end()-1
                arguments = parts(code, opening+1, closing(code, opening))
                for callee in names[call[1]]:
                    if len(arguments) != len(callee['params']):
                        continue
                    for i, parameter in enumerate(callee['params']):
                        if not parameter or not parameter['resize']:
                            continue
                        start, end = arguments[i]
                        argument = code[start:end].strip().lstrip('*').strip()
                        for own in function['params']:
                            if own and own['name'] == argument and not own['resize']:
                                own['resize'] = True
                                changed = True
    replacements = sorted((p['outer'] for f in functions for p in f['params']
                           if p and not p['resize']), reverse=True)
    for start in replacements:
        assert source[start:start+3] == '[*]'
        source = source[:start]+'[]'+source[start+3:]
    return source
