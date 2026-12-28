import Std

/- SuperLottoPlus • independent finite checks for the December 2026 study.
   Uniformity and independence of the actual draws are assumptions. -/
namespace SuperLottoPlus

structure SLOutcome where
  mains : List Nat
  mega : Nat
  deriving DecidableEq

variable {Hist : Type}

theorem sl_count_eq_one (Ω : List SLOutcome) (unique : Ω.Nodup)
    (o : SLOutcome) (legal : o ∈ Ω) : Ω.count o = 1 := by
  rw [unique.count, if_pos legal]

theorem sl_strategy_match_count (Ω : List SLOutcome) (unique : Ω.Nodup)
    (s : Hist → SLOutcome) (h : Hist) (legal : s h ∈ Ω) :
    Ω.count (s h) = 1 := by
  rw [unique.count, if_pos legal]

theorem sl_strategy_independent (Ω : List SLOutcome) (unique : Ω.Nodup)
    (s t : Hist → SLOutcome) (h : Hist) (hs : s h ∈ Ω) (ht : t h ∈ Ω) :
    Ω.count (s h) = Ω.count (t h) := by
  rw [sl_strategy_match_count Ω unique s h hs, sl_strategy_match_count Ω unique t h ht]

-- For every selected history, list every possible next outcome once.
theorem sl_conditional_uniform (Ω : List SLOutcome) (unique : Ω.Nodup)
    (history : List Hist) (stat : Hist → Bool) (o : SLOutcome) (legal : o ∈ Ω) :
    let next := (history.filter stat).flatMap (fun _ => Ω)
    next.count o * Ω.length = next.length := by
  dsimp
  rw [List.count_flatMap, List.length_flatMap]
  simp [Function.comp_def, unique.count, legal, List.map_const', List.sum_replicate_nat]

theorem sl_coverage_count (Ω picks : List SLOutcome) (unique : Ω.Nodup)
    (distinct : picks.Nodup) (legal : ∀ x, x ∈ picks → x ∈ Ω) :
    (Ω.filter picks.contains).length = picks.length := by
  have nodup : (Ω.filter picks.contains).Nodup := List.Pairwise.filter _ unique
  apply List.Perm.length_eq
  apply List.perm_iff_count.mpr
  intro a
  rw [nodup.count, distinct.count]
  by_cases h : a ∈ picks
  · simp [h, legal a h]
  · simp [h]

theorem sl_duplicate_no_extra (Ω picks : List SLOutcome) (a : SLOutcome) (h : a ∈ picks) :
    Ω.filter (a :: picks).contains = Ω.filter picks.contains := by
  have eq : (a :: picks).contains = picks.contains := by
    funext b
    by_cases e : b = a
    · simp [e, h]
    · simp [e]
  rw [eq]

def choose (n : Nat) : Nat → Nat
  | 0 => 1
  | k+1 => choose n k * (n-k) / (k+1)

def outcomes := choose 47 5 * 27
def matched (k : Nat) := choose 5 k * choose 42 (5-k)
def lattice := [5,4,3,2,1,0].flatMap fun k => [matched k, matched k * 26]
def prizes := [5,4,3,2,1,0].flatMap fun k =>
  if k ≥ 3 then [matched k, matched k * 26] else [matched k]

theorem sl_outcomes : outcomes = 41416353 := by decide
theorem sl_tier_total : lattice.length = 12 ∧ lattice.sum = outcomes := by decide
theorem sl_prizes : prizes = [1,26,210,5460,8610,223860,114800,559650,850668] ∧
    prizes.sum = 1763285 := by decide

set_option maxRecDepth 10000
set_option maxHeartbeats 4000000

-- Position zero is the smallest member of this game's pool.
def pool : List Nat := [36,37,38,39,41,42,43,44,46,47]
def wheel : List Nat :=
  [31,103,391,171,331,307,211,301,205,181,341,121,409,481,558,
   598,666,738,796,868,936,976,647,587,563,206,182,122,124,460,
   716,436,692,248,376,632,775,541,613,681,841,817,721,286,358,
   426,466,899,794,866,188,244,901]

def bits : Nat → Nat → Nat
  | 0, _ => 0
  | k+1, n => n % 2 + bits k (n/2)

def poolDraws := (List.range (2^10)).filter (fun x => bits 10 x == 5)

theorem sl_wheel_condition : choose 10 5 = 252 ∧ choose 47 5 = 1533939 := by decide
theorem sl_wheel_tickets_valid :
    pool.length = 10 ∧ pool.Pairwise (· < ·) ∧ pool.all (fun n => 1 ≤ n && n ≤ 47) = true ∧
    wheel.length = 53 ∧ wheel.eraseDups.length = 53 ∧
    wheel.all (fun x => x < 2^10 && bits 10 x == 5) = true := by decide +kernel

theorem sl_wheel_ok :
    poolDraws.length = choose 10 5 ∧
    poolDraws.all (fun x => wheel.any (fun y => bits 10 (x &&& y) ≥ 4)) = true := by
  decide +kernel

def predictions : List SLOutcome :=
  [⟨[36,37,38,39,41], 14⟩, ⟨[36,37,38,42,43], 15⟩,
   ⟨[36,37,38,44,46], 16⟩, ⟨[36,37,39,42,44], 17⟩,
   ⟨[36,37,39,43,46], 18⟩, ⟨[36,37,41,42,46], 19⟩,
   ⟨[36,37,41,43,44], 20⟩, ⟨[36,38,39,42,46], 21⟩,
   ⟨[36,38,39,43,44], 22⟩, ⟨[36,38,41,42,44], 23⟩,
   ⟨[36,38,41,43,46], 24⟩, ⟨[36,39,41,42,43], 25⟩,
   ⟨[36,39,41,44,46], 26⟩, ⟨[36,42,43,44,46], 27⟩,
   ⟨[37,38,39,42,47], 14⟩, ⟨[37,38,41,43,47], 15⟩,
   ⟨[37,39,41,44,47], 16⟩, ⟨[37,42,43,44,47], 17⟩,
   ⟨[38,39,41,46,47], 18⟩, ⟨[38,42,43,46,47], 19⟩,
   ⟨[39,42,44,46,47], 20⟩, ⟨[41,43,44,46,47], 21⟩,
   ⟨[36,37,38,44,47], 22⟩, ⟨[36,37,39,43,47], 23⟩,
   ⟨[36,37,41,42,47], 24⟩, ⟨[37,38,39,43,44], 25⟩,
   ⟨[37,38,41,42,44], 26⟩, ⟨[37,39,41,42,43], 27⟩,
   ⟨[38,39,41,42,43], 14⟩, ⟨[38,39,43,44,46], 15⟩,
   ⟨[38,39,43,44,47], 16⟩, ⟨[38,41,42,44,46], 17⟩,
   ⟨[38,41,42,44,47], 18⟩, ⟨[39,41,42,43,44], 19⟩,
   ⟨[39,41,42,43,46], 20⟩, ⟨[39,41,42,43,47], 21⟩,
   ⟨[36,37,38,46,47], 22⟩, ⟨[36,38,39,41,47], 23⟩,
   ⟨[36,38,42,43,47], 24⟩, ⟨[36,39,42,44,47], 25⟩,
   ⟨[36,39,43,46,47], 26⟩, ⟨[36,41,42,46,47], 27⟩,
   ⟨[36,41,43,44,47], 14⟩, ⟨[37,38,39,41,46], 15⟩,
   ⟨[37,38,42,43,46], 16⟩, ⟨[37,39,42,44,46], 17⟩,
   ⟨[37,41,43,44,46], 18⟩, ⟨[36,37,44,46,47], 19⟩,
   ⟨[37,39,41,46,47], 20⟩, ⟨[37,42,43,46,47], 21⟩,
   ⟨[38,39,41,42,44], 22⟩, ⟨[38,41,42,43,44], 23⟩,
   ⟨[36,38,44,46,47], 24⟩]

def valid (x : SLOutcome) : Bool :=
  x.mains.length == 5 && decide (x.mains.Pairwise (· < ·)) &&
  x.mains.all (fun n => 1 ≤ n && n ≤ 47) && 1 ≤ x.mega && x.mega ≤ 27

theorem sl_predictions_valid : predictions.all valid = true := by decide +kernel
theorem sl_predictions_nodup : predictions.Nodup := by decide +kernel
theorem sl_predictions_coverage (Ω : List SLOutcome) (unique : Ω.Nodup)
    (legal : ∀ x, x ∈ predictions → x ∈ Ω) :
    (Ω.filter predictions.contains).length = 53 := by
  rw [sl_coverage_count Ω predictions unique sl_predictions_nodup legal]
  rfl

theorem sl_scale : 7*outcomes < 290472336 ∧ 7*outcomes < 292201338 := by decide
theorem sl_ev_below_price : 8000000 < outcomes := by decide
theorem sl_breakeven : 1*outcomes = 41416353 := by decide
def other (i : Nat) := 3000000 * prizes[i]!
theorem sl_parimutuel_cowinner_bounds :
    7*outcomes < 100*other 0 ∧ 100*other 0 < 8*outcomes ∧
    outcomes < other 1 ∧ other 1 < 2*outcomes ∧
    15*outcomes < other 2 ∧ other 2 < 16*outcomes ∧
    395*outcomes < other 3 ∧ other 3 < 396*outcomes := by decide +kernel

def fromMask (m : Nat) :=
  ((List.range 10).filter (fun j => m.testBit j)).map (fun j => pool[j]!)
theorem sl_pool_rule :
    (((List.range 16).map (fun i => 47-i)).filter (fun n => n%5 != 0)).take 10 =
    pool.reverse := by decide +kernel
theorem sl_predictions_are_wheel :
    predictions.map SLOutcome.mains = wheel.map fromMask := by decide +kernel
theorem sl_predictions_algo_props :
    predictions.all (fun x => x.mains.all pool.contains && 14 ≤ x.mega) = true ∧
    predictions.map SLOutcome.mega = (List.range 53).map (fun i => 14 + i%14) := by
  decide +kernel

end SuperLottoPlus
