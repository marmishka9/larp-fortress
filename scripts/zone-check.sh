#!/usr/bin/env bash
# Проверка, что изменённые файлы входят в зону задачи.
# Использование: scripts/zone-check.sh <task.yaml> [baseline-ref]
set -euo pipefail

task="${1:?usage: zone-check.sh <task.yaml> [baseline-ref]}"
base="${2:-HEAD}"
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"

ruby - "$task" "$base" "${3:-}" <<'RUBY'
require "yaml"

task_file, base, task_id = ARGV
doc = YAML.load_file(task_file)
if doc["tasks"].is_a?(Array)
  abort "#{task_file}: milestone file, pass task id" if task_id.to_s.empty?
  doc = doc["tasks"].find { |t| t["id"] == task_id }
  abort "#{task_file}: task #{task_id} not found" unless doc
end
zones = doc["zone"]
abort "#{task_file}: no zone" unless zones.is_a?(Array) && !zones.empty?

def glob_to_regex(glob)
  glob += "**" if glob.end_with?("/")
  re = Regexp.escape(glob)
  re = re.gsub('\\*\\*', '.*')
  re = re.gsub('\\*', '[^/]*')
  Regexp.new("\\A#{re}\\z")
end

patterns = zones.map { |z| glob_to_regex(z) }

changed = []
changed.concat(`git diff --name-only #{base}`.lines.map(&:strip))
changed.concat(`git ls-files --others --exclude-standard`.lines.map(&:strip))
changed.reject!(&:empty?)
changed.reject! do |p|
  p.start_with?(".git/", "build/", ".godot/", "bench/results/")
end
changed.uniq!

violations = changed.reject do |path|
  patterns.any? { |re| re.match?(path) }
end

if violations.empty?
  puts "zone ok: #{changed.size} files in #{zones.join(', ')}"
else
  warn "zone violations for #{task_file}:"
  violations.each { |v| warn " - #{v}" }
  exit 1
end
RUBY
