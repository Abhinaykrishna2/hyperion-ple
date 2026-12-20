# Testing Hyperion

Use Colab or Kaggle for synthetic tests. Keep all real tasks behind the [official evaluator](https://github.com/google-research/ple/tree/5cf736f8b6e6f28eea71cae52de0c3bedaa88fa2).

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

### File simulator

Set the loopback model environment described below and run `make delivery`, then `HYPERION_CALLS=18 ./delivery 0`. Cases 0 to 7 use the original measurements. Cases 8 to 15 change the readings and reverse the label order. Odd cases request a split. Only five literal commands change the simulated state. No shell command is executed.

Each row reports case, calls, tokens, input mask at the last write, file present, correct label, readback after the last write, exact acknowledgement, error and success. Success requires both reads before the last write, the right saved label, readback, the exact acknowledgement and no harness error.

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

We ran the [Google kit](https://github.com/google-research/ple/tree/5cf736f8b6e6f28eea71cae52de0c3bedaa88fa2) with Kaggle's GPT-OSS 120B endpoint, temperature zero, medium reasoning effort and a 6,144 token output limit. All three file and MCP pairs passed. The first run also passed cancellation. The table excludes cancellation and connection checks.

| Run | File calls | MCP calls | Unusable replies | Input tokens | Output tokens |
|---|---:|---:|---:|---:|---:|
| 1 | 7 | 6 | 4 | 9,691 | 2,699 |
| 2 | 11 | 5 | 8 | 11,757 | 4,079 |
| 3 | 7 | 8 | 6 | 11,202 | 2,859 |

An earlier high effort version failed on a timeout in its second file check. These short tests measure compatibility. We have no development score for GPT-OSS.

## Reproduce the synthetic checks

On an authorized Colab or Kaggle runtime with a C17 compiler, Make, pthreads and the development packages for cJSON, libcurl, CivetWeb and OpenSSL, run the following from the repository root.

```sh
make test
./joins --prompts
HYPERION_TRANSFER=1 ./joins --prompts
```

The tests use scripted model replies and tool frames. They check session reuse, discovery, a six-call fork and join, history limits, invalid IDs, partial review and two families of synthetic measurements. A loopback server on port 19139 tests timeout recovery, an invalid request and cancellation during backoff. The expected errors are HTTP 400 and 408. No token or benchmark download is needed.

For the optional live diagnostic, use an OpenAI-compatible model server on that same authorized runtime. Set `HYPERION_URL` to its full chat completions URL and `HYPERION_MODEL` to the served name. The fixture alternates summary and selected-evidence conditions on six inputs, with three repetitions per condition. It forces the last decision and supplies the selected IDs. It measures neither autonomous selection nor end-to-end task success.

```sh
./joins --live
HYPERION_AUDIT=1 ./joins --live
HYPERION_TRANSFER=1 ./joins --live
HYPERION_TRANSFER=1 HYPERION_AUDIT=1 ./joins --live
```

The CSV's `truth` column records the physical outcome even when a reading was withheld. Report abstentions on missing measurements separately. Scenario 0 omits numbers in the summaries, scenario 1 adds a potentially misleading interpretation and scenario 2 replaces a reading with a distractor.

### Document probes

Use public synthetic text on standard input. `./joins --fold` tests line folding alone. `./joins --prompt` prints the final node's user message for a matched comparison. `./joins --answer` sends that message with the final node's system prompt to the configured keyless test server. It reports the answer and token counts with a 100-token output limit. These probes bypass branching and tools.

### Live WebSocket check

For an independent integration test on that runtime, set `MODEL_BASE_URL` to the loopback server URL ending in `/v1`, set `MODEL_NAME` and use a dummy `MODEL_API_KEY` with a keyless server. Run the following in an isolated runtime. The synthetic client only connects to loopback. It maps two literal commands to fixed measurements and never executes model text.

```sh
make hyperion live
export HYPERION_AUDIT=1 HYPERION_RECEIPTS=2 HYPERION_TRACE=1
PORT=19136 HYPERION_CALLS=12 HYPERION_HEIGHT=1 HYPERION_NODES=3 ./hyperion 2>trace.log &
pid=$!
sleep 1
./live
kill "$pid"
```

The 12 rows alternate free strategy and an explicit request for two branches. A success requires both readings and the exact label. A `seen` value of 3 means both readings reached the client. Compare fork events in the trace against requested splits. Run `HYPERION_TRANSFER=1 ./live` against a fresh server to switch from addition to subtraction with different commands, readings and labels. Each diagnostic covers only two distinct cases.

## Entry boundary

`serve.py` and `harness.py` only launch the native executable. C owns the WebSocket, model requests, tool protocol, channels, prompts and memory. Tool actions go to the evaluator.

Run the kit and Docker on the same machine. Use `kit validate` and `kit build` to check the entry without inference. Both `kit check` and `kit check --no-smoke` can call the model. Check the [funding and data rules](rules.md) first. A successful `kit up` only confirms startup. Verify the full check and the exported artifacts before submission.

The [MIT license](LICENSE) covers this software. It grants no rights to competition data or other third-party materials.
