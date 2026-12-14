#!/usr/bin/env bash
# Валидация файлов задач и этапов. Использует ruby (psych есть на macOS).
#
# Использование:
#   scripts/validate-tasks.sh [--strict] [file ...]
#
# Без аргументов проверяет все tasks/**/*.yaml (как CI).
# Аргументы-файлы ограничивают проверку (удобно гонять одну задачу/пару).
#
# --strict — режим Definition of Done: задача, объявленная закрытой
# (`state: done`, либо без `state`, но с `critic.verdict: approve`), обязана
# иметь:
#   - critic.verdict = approve;
#   - critic.report — существующий файл отчёта (tasks/reviews/...);
#   - evidence — непустой список существующих логов (tasks/evidence/...).
# Обычный режим (без флага) проверяет только структуру, как раньше.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"

usage() {
  sed -n '2,16p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
}

strict=0
files=()
for arg in "$@"; do
  case "$arg" in
    --strict) strict=1 ;;
    -h|--help) usage; exit 0 ;;
    -*)
      echo "validate-tasks: unknown option $arg" >&2
      exit 2
      ;;
    *) files+=("$arg") ;;
  esac
done

file_list=""
if (( ${#files[@]} > 0 )); then
  file_list="$(printf '%s\n' "${files[@]}")"
fi

TASK_FILES="$file_list" ruby - "$strict" <<'RUBY'
require "yaml"

strict = ARGV[0] == "1"

REQUIRED = %w[id milestone title goal zone contracts depends_on parallel_safe checks acceptance report]
OWNERS = %w[orchestrator architect designer coder content tester perf reviewer critic integrator]
STATES = %w[draft ready in_progress review done blocked]
VERDICTS = ["approve", "needs work", "pending"]
# Единый лимит параллелизма — AGENTS.md §4 (2–18).
MAX_PARALLEL = 18

errors = []
ids = {}

def nonempty_string?(v)
  v.is_a?(String) && !v.strip.empty?
end

def string_list?(v)
  v.is_a?(Array) && !v.empty? && v.all? { |e| nonempty_string?(e) }
end

def resolve(path)
  path.is_a?(String) ? path : path.to_s
end

def check_task(t, file, errors, ids, strict)
  REQUIRED.each do |k|
    errors << "#{file}: #{t["id"] || "?"}: missing #{k}" unless t.key?(k)
  end
  id = t["id"].to_s
  unless id =~ /\A[A-Z][A-Z0-9]*(?:[-.][A-Z0-9]+)+\z/
    errors << "#{file}: bad id #{id.inspect}"
  end
  errors << "#{file}: duplicate id #{id}" if ids.key?(id)
  ids[id] = file
  if t["parallel_safe"] == false
    r = t["reason"].to_s
    errors << "#{file}: #{id}: parallel_safe=false needs reason >= 20 chars" if r.length < 20
  end
  if t.key?("owner") && !OWNERS.include?(t["owner"])
    errors << "#{file}: #{id}: bad owner #{t["owner"].inspect}"
  end
  checks = t["checks"]
  if checks.is_a?(Hash)
    errors << "#{file}: #{id}: checks.build missing" unless checks.key?("build")
    errors << "#{file}: #{id}: checks.test missing" unless checks.key?("test")
  end

  if t.key?("state") && !STATES.include?(t["state"])
    errors << "#{file}: #{id}: bad state #{t["state"].inspect}"
  end
  if t.key?("batch") && !nonempty_string?(t["batch"])
    errors << "#{file}: #{id}: batch must be a non-empty string"
  end
  if t.key?("evidence") && !string_list?(t["evidence"])
    errors << "#{file}: #{id}: evidence must be a non-empty list of paths"
  end
  if t.key?("caused_by") && !string_list?(t["caused_by"])
    errors << "#{file}: #{id}: caused_by must be a non-empty list of ids"
  end

  critic = t["critic"]
  if critic && !critic.is_a?(Hash)
    errors << "#{file}: #{id}: critic must be an object"
    critic = nil
  end
  if critic && critic.key?("verdict") && !VERDICTS.include?(critic["verdict"])
    errors << "#{file}: #{id}: bad critic.verdict #{critic["verdict"].inspect}"
  end
  if critic && critic.key?("report") && !nonempty_string?(critic["report"])
    errors << "#{file}: #{id}: critic.report must be a non-empty path"
  end

  return unless strict

  verdict = critic.is_a?(Hash) ? critic["verdict"].to_s : ""
  claimed_done = t["state"] == "done" || (!t.key?("state") && verdict == "approve")
  return unless claimed_done

  if verdict != "approve"
    errors << "#{file}: #{id}: done requires critic.verdict=approve (got #{verdict.inspect})"
  end

  report = critic.is_a?(Hash) ? resolve(critic["report"]).strip : ""
  if report.empty?
    errors << "#{file}: #{id}: done requires critic.report path"
  elsif !File.file?(report)
    errors << "#{file}: #{id}: critic.report not found: #{report}"
  end

  evidence = t["evidence"]
  if !evidence.is_a?(Array) || evidence.empty?
    errors << "#{file}: #{id}: done requires evidence"
  else
    evidence.each do |p|
      path = resolve(p).strip
      errors << "#{file}: #{id}: evidence not found: #{path}" unless File.file?(path)
    end
  end
end

list = ENV["TASK_FILES"].to_s.split("\n").reject(&:empty?)
files = list.empty? ? Dir.glob("tasks/**/*.yaml").sort : list

files.each do |file|
  next if File.basename(file).start_with?("schema")
  unless File.file?(file)
    errors << "#{file}: no such file"
    next
  end
  doc = YAML.load_file(file)
  next unless doc.is_a?(Hash)

  if doc["tasks"].is_a?(Array)
    doc["tasks"].each { |t| check_task(t, file, errors, ids, strict) }
    doc["waves"]&.each do |w|
      n = w["parallel"].to_i
      if n > MAX_PARALLEL
        errors << "#{file}: wave #{w["name"]}: parallel #{n} > #{MAX_PARALLEL} (AGENTS.md §4)"
      end
    end
  elsif doc["id"]
    check_task(doc, file, errors, ids, strict)
  else
    errors << "#{file}: not a task or milestone file"
  end
end

if errors.empty?
  puts "tasks ok: #{ids.size}#{" (strict)" if strict}"
else
  warn "task validation failed#{" (strict)" if strict}:"
  errors.each { |e| warn " - #{e}" }
  exit 1
end
RUBY
