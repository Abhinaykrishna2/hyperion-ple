# Testing Hyperion

Run development tasks with the [official evaluator](https://github.com/google-research/ple/tree/5cf736f8b6e6f28eea71cae52de0c3bedaa88fa2).

## Controls

| Variable | Default | Accepted range |
|---|---:|---|
| `HYPERION_CALLS` | 32 | 1 to 96 |
| `HYPERION_NODES` | 12 | 1 to 24, including root |
| `HYPERION_HEIGHT` | 3 | 0 to 4, root at 0 |
| `HYPERION_RECEIPTS` | 1 | 0 for summaries, 1 for selected evidence, 2 to include a sole tool result by default |
| `HYPERION_AUDIT` | 0 | 0 permits tool use during review, 1 closes tools |
| `HYPERION_TRACE` | 0 | 1 traces tool results by ID without their contents |

Mode 2 forwards a child's sole tool result if it has made no valid selection. An explicit empty list suppresses that fallback. Multiple results still require a choice. A tool result can be an error. Its presence alone does not establish a finding.

Children use their fifth visit to return a finding. A child that still asks for a tool returns an incomplete status instead. Without an explicit selection, that status carries up to two recent local tool results if evidence sharing is enabled. The scheduler reserves one third of the call limit, rounded down, with a minimum of four calls for the root. A smaller budget goes entirely to the root.

In default mode the first proposed answer after earlier work gets a review if at least two calls remain. The root can still write, read and correct a file. It cannot create more children during review. A repeated shell command is skipped until another command, a server action or a split intervenes.

With the audit enabled, a root proposal after earlier work triggers one fresh review if a call remains. The reviewer sees the proposal and visible evidence with tools closed. A proposal on the last allowed call already uses the check format. The review consumes the same call budget. It can revise the answer but cannot repair files.

The audit also catches a child that tries to finish the entire task on its first visit. If it sends `done` without a valid selection and more than four calls remain, it gets one chance to check its own assignment. The trace marks this as `event=recheck`. A normal `return` always goes straight to the parent.

If branches stall, the root receives an interruption count and, with selection enabled, partial evidence from each unfinished branch. The event stream on stderr includes call, node, height, visit, parent, action and token counts. Keep traces private.

When a split would exceed the height, node or call limit, the trace reports `fork_denied`. The node can see its proposed questions on its next working turn. They stay out of shared evidence and final review. A refused split launches no child and executes no proposed command.

Follow an observation by its task-local `id` from `event=tool` through `event=join` to `event=context`. A join distinguishes a model selection from a record sent to the parent. In a context event, `stored` means the saved record fit, `partial` means the middle was omitted and `absent` means a visible record did not fit. Storage itself is capped at 12,000 bytes. Reaching the root does not show that the model used the record correctly.

For command output of at least 12,000 bytes, Hyperion stores adjacent identical lines once with their additional count when this saves space. A literal count marker disables folding for that output. If the record is still too large, Hyperion keeps the beginning and end around an `[omitted]` marker. Task instructions stay intact.

## Reopen a result

When visible history exceeds 30,000 bytes, Hyperion looks for a word in the node's assignment that identifies a single tool action. For example, `maple` matches `logs/maple.txt` but skips `maplewood.txt`. Shared words carry no weight. If two words point to different records, neither gets priority. The search uses the first 64 words of four or more characters and checks the start of each action's first line. It ignores tool output.

Hyperion shows the matching record in full and marks it with `event=focus` in the trace. Other results may appear as previews. A working node can override the choice by sending `{"recall":3}` alone. Its next visit shows the entire stored result 3 within the same history budget. This costs one turn. It neither repeats the command nor changes which results travel to the parent.

Only a tool ID already visible to that node is eligible. A mixed action, a sibling's private ID or a summary ID is rejected. Recall cannot restore bytes lost at the storage cap. If they matter, request a narrower observation while tools are available.

## Match a finding to its source

When two logs matter, Hyperion can show a passage from each. For each partial result with at least 384 bytes available it checks the assignment and the visible finding from the node that produced the result. Of the first 64 words in each, it takes the longest word of 4 to 96 characters that occurs once in the stored output. A tie goes to the first match. Matching ignores case and treats an underscore as part of a word.

With a short action header, a working node sees the matching line up to 96 bytes either side of the match. Final review can retain that passage between the beginning and end. A missing match leaves ordinary excerpts in place. A nearby value might refer to another item. The match provides context, never proof that a value belongs to a particular item.

## Model requests

For GPT-OSS 120B, Hyperion describes one function and asks the model to use it even for a final answer. Each response must contain one completed call to `hyperion`. The scheduler reads the arguments and ignores message text. Other models use the JSON object in the message. The harness never looks for commands inside prose.

The model client makes up to three attempts on a timeout, dropped connection, HTTP 429 or server error. It discards a failed response before waiting four seconds and then eight seconds. A cancellation or task deadline ends the wait. HTTP 400 stops immediately.

## Official evaluation

Use the [development runner](https://github.com/google-research/ple/blob/5cf736f8b6e6f28eea71cae52de0c3bedaa88fa2/eval/README.md) on a clean checkout. Keep the output private with `--no-export`. Record the exact commits, dataset revision, model, judge, limits and seed before the run. Save task scores separately from artifact acceptance. Keep missing results and retries in the record.

Earlier compatibility checks used synthetic inputs through Kaggle Benchmarks before [the organizer clarification](https://www.kaggle.com/competitions/physical-engineerings-last-exam/discussion/762866). They received no PLE task data. We exclude those checks from the competition results. Do not use that proxy or its model quota for development, judging or release checks.

## Entry boundary

`serve.py` and `harness.py` only launch the native executable. C owns the WebSocket, model requests, tool protocol, channels, prompts and memory. Tool actions go to the evaluator.

Run the kit and Docker on the same machine. Use `kit validate` and `kit build` to check the entry without inference. Both `kit check` and `kit check --no-smoke` can call the model. Check the [funding and data rules](rules.md) first. A successful `kit up` only confirms startup. Verify the full check and the exported artifacts before submission.

The [MIT license](LICENSE) covers this software. It grants no rights to competition data or other third-party materials.
