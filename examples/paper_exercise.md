**Order #1: SELL 50 @ 101**

No bids to match against → rests.

```text
ASKS: 101 — [#1: 50]
BIDS: (empty)
```

**Order #2: SELL 30 @ 102**

Still no bids → rests. 102 is worse than 101, so it sits below #1.

```text
ASKS: 101 — [#1: 50]
      102 — [#2: 30]
BIDS: (empty)
```

**Order #3: SELL 20 @ 101**

Still no bids → rests. Same price as #1, so it joins behind #1 (FIFO).

```text
ASKS: 101 — [#1: 50] → [#3: 20]
      102 — [#2: 30]
BIDS: (empty)
```

**Order #4: BUY 40 @ 99**

Best ask is 101. Since 99 < 101, it cannot match → rests.

```text
ASKS: 101 — [#1: 50] → [#3: 20]
      102 — [#2: 30]

BIDS: 99 — [#4: 40]
```

**Order #5: BUY 60 @ 101**

Best ask is 101. Since 101 >= 101, matching begins.

- #5 takes 50 from #1 → Trade 1: BUY #5, SELL #1, 50 @ 101.
- Remaining quantity = 10.
- #5 takes 10 from #3 → Trade 2: BUY #5, SELL #3, 10 @ 101.
- #5 is completely filled. #3 has 10 remaining.

```text
ASKS: 101 — [#3: 10]
      102 — [#2: 30]

BIDS: 99 — [#4: 40]
```

**Order #6: SELL MARKET 70**

Market Sell matches against bids, not asks. Its price is ignored.

- Best bid is 99, with 40 available.
- #6 sells 40 to #4 → Trade 3: BUY #4, SELL #6, 40 @ 99.
- Remaining quantity = 30.
- No more bids → remaining 30 is discarded. Market orders do not rest.

```text
ASKS: 101 — [#3: 10]
      102 — [#2: 30]

BIDS: (empty)
```

---

### Final Trades

| Trade | Buyer | Seller | Price | Quantity |
|---|---|---|---:|---:|
| 1 | #5 | #1 | 101 | 50 |
| 2 | #5 | #3 | 101 | 10 |
| 3 | #4 | #6 | 99 | 40 |

### Final Order Book

```text
ASKS: 101 — [#3: 10]
      102 — [#2: 30]

BIDS: (empty)
```

**Summary:**
- Total trades: 3
- Resting bid levels: 0
- Resting ask levels: 2
- Unfilled Market Sell quantity: 30 (discarded)